#include "Visibility.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "Geometry.h"

// Principe :
// Une face est cachée si l'espace JUSTE DEVANT elle est entièrement rempli par
// d'autres brushes solides (opaques, statiques). Des échantillons éliminent
// rapidement les faces visibles, puis un découpage vérifie que l'union des
// brushes couvre toute la face juste devant sa surface.
//
// - Les outils transparents (hint, skip, clip, trigger, invisible, areaportal...)
//   ne masquent rien et ne sont jamais modifiés.
// - Seuls worldspawn et func_detail participent.
// - Les brushes avec displacement sont ignorés.

namespace
{
	constexpr double PROBE_DIST = 0.25;
	constexpr double COVERAGE_PROBE_DIST = 0.00001;
	constexpr double INSIDE_EPS = 0.001;
	constexpr double EDGE_INSET = 0.5;
	constexpr double SAMPLE_STEP = 16.0;
	constexpr int MIN_GRID = 3;
	constexpr int MAX_GRID = 48;
	constexpr double CELL_SIZE = 512.0;
	constexpr int64_t MAX_CELLS_PER_BRUSH = 4096;

	struct Vec2 { double x, y; };

	std::string Upper(std::string s)
	{
		for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		return s;
	}

	bool IsSeeThroughTool(const std::string& mat)
	{
		const std::string m = Upper(mat);
		if (m.rfind("TOOLS/", 0) != 0)
			return false;
		return !(m == "TOOLS/TOOLSNODRAW" || m == "TOOLS/TOOLSBLACK" ||
			m == "TOOLS/TOOLSSKYBOX" || m == "TOOLS/TOOLSSKYBOX2D" ||
			m == "TOOLS/TOOLSBLOCKLIGHT" || m == "TOOLS/TOOLSBLOCK_LOS");
	}

	bool IsLikelyTranslucent(const std::string& mat)
	{
		const std::string m = Upper(mat);
		static const char* keys[] = { "WATER", "GLASS", "WINDOW", "FENCE", "GRATE", "TRANS", "CHAINLINK", "LADDER" };
		for (const char* k : keys)
			if (m.find(k) != std::string::npos)
				return true;
		return false;
	}

	bool InsideBrush(const Brush& b, const Vec3& p)
	{
		if (p.x < b.min.x - INSIDE_EPS || p.x > b.max.x + INSIDE_EPS ||
			p.y < b.min.y - INSIDE_EPS || p.y > b.max.y + INSIDE_EPS ||
			p.z < b.min.z - INSIDE_EPS || p.z > b.max.z + INSIDE_EPS)
			return false;

		for (const Plane& pl : b.planes)
			if (Dot(pl.n, p) - pl.d > INSIDE_EPS)
				return false;
		return true;
	}

	struct CellKey
	{
		int x, y, z;
		bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
	};

	struct CellHash
	{
		size_t operator()(const CellKey& k) const
		{
			return (static_cast<size_t>(k.x) * 73856093u) ^ (static_cast<size_t>(k.y) * 19349663u) ^ (static_cast<size_t>(k.z) * 83492791u);
		}
	};

	int CellOf(double v) { return static_cast<int>(std::floor(v / CELL_SIZE)); }

	std::vector<Vec3> BuildSamples(const Face& f, const Vec3& n)
	{
		std::vector<Vec3> out;
		const auto& pts = f.vertices;
		if (pts.size() < 3)
			return out;

		const Vec3 ref = (std::fabs(n.z) < 0.9) ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
		const Vec3 u = Normalize(Cross(n, ref));
		const Vec3 v = Normalize(Cross(n, u));
		const Vec3 origin = f.center;

		std::vector<Vec2> poly;
		poly.reserve(pts.size());
		double minU = 1e30, maxU = -1e30, minV = 1e30, maxV = -1e30;
		for (const Vec3& p : pts)
		{
			const Vec2 q{ Dot(p - origin, u), Dot(p - origin, v) };
			poly.push_back(q);
			minU = std::min(minU, q.x); maxU = std::max(maxU, q.x);
			minV = std::min(minV, q.y); maxV = std::max(maxV, q.y);
		}

		double area2 = 0.0;
		for (size_t i = 0; i < poly.size(); ++i)
		{
			const Vec2& a = poly[i];
			const Vec2& b = poly[(i + 1) % poly.size()];
			area2 += a.x * b.y - b.x * a.y;
		}
		if (std::fabs(area2) < 1e-6)
			return out;
		const double orient = area2 > 0 ? 1.0 : -1.0;

		const double extent = std::min(maxU - minU, maxV - minV);
		const double inset = std::min(EDGE_INSET, extent * 0.25);

		auto edgeDistance = [&](const Vec2& p) -> double
			{
				double best = 1e30;
				for (size_t i = 0; i < poly.size(); ++i)
				{
					const Vec2& a = poly[i];
					const Vec2& b = poly[(i + 1) % poly.size()];
					const double ex = b.x - a.x, ey = b.y - a.y;
					const double len = std::sqrt(ex * ex + ey * ey);
					if (len < 1e-9)
						continue;
					best = std::min(best, orient * (ex * (p.y - a.y) - ey * (p.x - a.x)) / len);
				}
				return best;
			};

		auto to3D = [&](const Vec2& q) { return origin + u * q.x + v * q.y; };
		auto accept = [&](const Vec2& q) { return edgeDistance(q) >= inset - 1e-9; };
		auto pullIn = [&](const Vec2& q, double dist)
			{
				const double len = std::sqrt(q.x * q.x + q.y * q.y);
				if (len < 1e-9)
					return q;
				const double k = 1.0 - std::min(dist / len, 0.5);
				return Vec2{ q.x * k, q.y * k };
			};

		out.push_back(origin);

		for (const Vec2& q : poly)
		{
			for (double t : { inset * 2.0, inset * 4.0, inset * 8.0 })
			{
				const Vec2 s = pullIn(q, t);
				if (accept(s))
				{
					out.push_back(to3D(s));
					break;
				}
			}
		}

		for (size_t i = 0; i < poly.size(); ++i)
		{
			const Vec2& a = poly[i];
			const Vec2& b = poly[(i + 1) % poly.size()];
			const Vec2 s = pullIn({ (a.x + b.x) * 0.5, (a.y + b.y) * 0.5 }, inset * 2.0);
			if (accept(s))
				out.push_back(to3D(s));
		}

		const int nu = std::min(std::max(static_cast<int>(std::ceil((maxU - minU) / SAMPLE_STEP)), MIN_GRID), MAX_GRID);
		const int nv = std::min(std::max(static_cast<int>(std::ceil((maxV - minV) / SAMPLE_STEP)), MIN_GRID), MAX_GRID);
		for (int i = 0; i < nu; ++i)
			for (int j = 0; j < nv; ++j)
			{
				const Vec2 s{ minU + (maxU - minU) * (i + 0.5) / nu, minV + (maxV - minV) * (j + 0.5) / nv };
				if (accept(s))
					out.push_back(to3D(s));
			}

		return out;
	}

	using Polygon = std::vector<Vec3>;

	bool HasArea(const Polygon& polygon)
	{
		if (polygon.size() < 3)
			return false;
		Vec3 area{ 0, 0, 0 };
		for (size_t i = 1; i + 1 < polygon.size(); ++i)
			area = area + Cross(polygon[i] - polygon[0], polygon[i + 1] - polygon[0]);
		return Length(area) > 1e-12;
	}

	void SplitPolygon(const Polygon& polygon, const Plane& plane, const Vec3& offset,
		Polygon& inside, Polygon& outside)
	{
		for (size_t i = 0; i < polygon.size(); ++i)
		{
			const Vec3& a = polygon[i];
			const Vec3& b = polygon[(i + 1) % polygon.size()];
			const double da = Dot(plane.n, a + offset) - plane.d;
			const double db = Dot(plane.n, b + offset) - plane.d;
			if (da <= 0.0) inside.push_back(a);
			else outside.push_back(a);
			if ((da < 0.0 && db > 0.0) || (da > 0.0 && db < 0.0))
			{
				const Vec3 intersection = a + (b - a) * (da / (da - db));
				inside.push_back(intersection);
				outside.push_back(intersection);
			}
			else if (da == 0.0 && db > 0.0)
				outside.push_back(a);
			else if (da > 0.0 && db == 0.0)
				outside.push_back(b);
		}
	}

	bool FullyCovered(const Face& face, const Vec3& normal, const std::vector<int>& candidates,
		const std::vector<Brush>& brushes)
	{
		const Vec3 offset = normal * COVERAGE_PROBE_DIST;
		std::vector<Polygon> remaining{ face.vertices };
		constexpr size_t MAX_FRAGMENTS = 4096;
		for (int index : candidates)
		{
			std::vector<Polygon> next;
			for (const Polygon& polygon : remaining)
			{
				Polygon inside = polygon;
				// A brush must cover both the surface and a point just in front of it.
				for (const Vec3& probeOffset : { Vec3{ 0, 0, 0 }, offset })
				{
					for (const Plane& plane : brushes[index].planes)
					{
						Polygon clipped, outside;
						SplitPolygon(inside, plane, probeOffset, clipped, outside);
						if (HasArea(outside))
							next.push_back(std::move(outside));
						if (next.size() > MAX_FRAGMENTS)
							return false;
						inside = std::move(clipped);
						if (!HasArea(inside))
							break;
					}
					if (!HasArea(inside))
						break;
				}
			}
			remaining = std::move(next);
			if (remaining.empty())
				return true;
		}
		return false;
	}
}

void Visibility::DetectHiddenFaces(std::vector<Brush>& brushes, bool verbose, unsigned threads)
{
	const size_t brushCount = brushes.size();

	for (auto& b : brushes)
		for (auto& f : b.faces)
			f.hidden = false;

	// --- Classification des brushes ---
	std::vector<char> isSolid(brushCount, 0);
	int ignoredEntity = 0, ignoredTool = 0, ignoredDisp = 0, ignoredBroken = 0;

	for (size_t i = 0; i < brushCount; ++i)
	{
		const Brush& b = brushes[i];
		if (b.className != "worldspawn" && b.className != "func_detail") { ++ignoredEntity; continue; }
		if (b.hasDisplacement) { ++ignoredDisp; continue; }
		if (b.planes.size() < 4 || b.planes.size() != b.faces.size()) { ++ignoredBroken; continue; }
		// Brush mal forme : plan mal oriente ou points hors du volume => volume faux qui cache tout.
		{
			bool valid = true;
			Vec3 pmn{ 1e30, 1e30, 1e30 }, pmx{ -1e30, -1e30, -1e30 };
			for (const Face& f : b.faces)
			{
				if (f.vertices.size() < 3) { valid = false; break; }
				for (const Vec3* p : { &f.p1, &f.p2, &f.p3 })
				{
					pmn = { std::min(pmn.x, p->x), std::min(pmn.y, p->y), std::min(pmn.z, p->z) };
					pmx = { std::max(pmx.x, p->x), std::max(pmx.y, p->y), std::max(pmx.z, p->z) };
					for (const Plane& pl : b.planes)
						if (Dot(pl.n, *p) - pl.d > 0.5) { valid = false; break; }
					if (!valid) break;
				}
				if (!valid) break;
			}
			constexpr double BOX_TOL = 1.0;
			if (valid && (b.min.x < pmn.x - BOX_TOL || b.min.y < pmn.y - BOX_TOL || b.min.z < pmn.z - BOX_TOL ||
				b.max.x > pmx.x + BOX_TOL || b.max.y > pmx.y + BOX_TOL || b.max.z > pmx.z + BOX_TOL))
				valid = false;
			if (!valid) { ++ignoredBroken; continue; }
		}

		bool ok = true;
		for (const Face& f : b.faces)
			if (IsSeeThroughTool(f.material) || IsLikelyTranslucent(f.material)) { ok = false; break; }
		if (!ok) { ++ignoredTool; continue; }

		isSolid[i] = 1;
	}

	// --- Grille spatiale ---
	std::unordered_map<CellKey, std::vector<int>, CellHash> grid;
	std::vector<int> largeBrushes;
	for (size_t i = 0; i < brushCount; ++i)
	{
		if (!isSolid[i])
			continue;
		const Brush& b = brushes[i];
		const int x0 = CellOf(b.min.x), x1 = CellOf(b.max.x);
		const int y0 = CellOf(b.min.y), y1 = CellOf(b.max.y);
		const int z0 = CellOf(b.min.z), z1 = CellOf(b.max.z);
		const int64_t cells = int64_t(x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1);
		if (cells > MAX_CELLS_PER_BRUSH)
		{
			largeBrushes.push_back(static_cast<int>(i));
			continue;
		}
		for (int x = x0; x <= x1; ++x)
			for (int y = y0; y <= y1; ++y)
				for (int z = z0; z <= z1; ++z)
					grid[{x, y, z}].push_back(static_cast<int>(i));
	}

	std::atomic<int> hiddenAtomic{ 0 };

	auto processFace = [&](size_t brushIndex, Face& f, std::vector<int>& candidates,
		std::vector<uint32_t>& stamp, uint32_t& stampId, std::ostringstream& log)
		{
			if (f.vertices.size() < 3)
				return;

			const Vec3 n = Normalize(f.normal);
			if (Length(n) < 1e-6)
				return;

			const Vec3 off = n * PROBE_DIST;
			const Vec3 mn{ std::min(f.min.x, f.min.x + off.x), std::min(f.min.y, f.min.y + off.y), std::min(f.min.z, f.min.z + off.z) };
			const Vec3 mx{ std::max(f.max.x, f.max.x + off.x), std::max(f.max.y, f.max.y + off.y), std::max(f.max.z, f.max.z + off.z) };

			candidates.clear();
			if (++stampId == 0)
			{
				std::fill(stamp.begin(), stamp.end(), 0);
				stampId = 1;
			}
			auto consider = [&](int bi)
				{
					if (static_cast<size_t>(bi) == brushIndex || stamp[bi] == stampId)
						return;
					stamp[bi] = stampId;
					const Brush& B = brushes[bi];
					if (B.max.x < mn.x - INSIDE_EPS || B.min.x > mx.x + INSIDE_EPS ||
						B.max.y < mn.y - INSIDE_EPS || B.min.y > mx.y + INSIDE_EPS ||
						B.max.z < mn.z - INSIDE_EPS || B.min.z > mx.z + INSIDE_EPS)
						return;
					candidates.push_back(bi);
				};

			for (int bi : largeBrushes)
				consider(bi);

			for (int x = CellOf(mn.x); x <= CellOf(mx.x); ++x)
				for (int y = CellOf(mn.y); y <= CellOf(mx.y); ++y)
					for (int z = CellOf(mn.z); z <= CellOf(mx.z); ++z)
					{
						auto it = grid.find({ x, y, z });
						if (it == grid.end())
							continue;
						for (int bi : it->second)
							consider(bi);
					}

			if (candidates.empty())
				return;

			const std::vector<Vec3> samples = BuildSamples(f, n);
			if (samples.empty())
				return;

			int lastHit = candidates[0];
			for (const Vec3& s : samples)
			{
				const Vec3 probe = s + off;
				if (InsideBrush(brushes[lastHit], probe))
					continue;

				bool covered = false;
				for (int bi : candidates)
				{
					if (bi != lastHit && InsideBrush(brushes[bi], probe))
					{
						lastHit = bi;
						covered = true;
						break;
					}
				}
				if (!covered)
					return;
			}

			if (!FullyCovered(f, n, candidates, brushes))
				return;

			f.hidden = true;
			++hiddenAtomic;
			log << "Face " << f.id << " (Brush " << brushes[brushIndex].id << ") HIDDEN"
				<< " material=" << f.material << " samples=" << samples.size() << " by=" << brushes[lastHit].id << "\n";
		};

	std::vector<std::pair<size_t, size_t>> tasks;
	for (size_t i = 0; i < brushCount; ++i)
	{
		if (!isSolid[i])
			continue;
		for (size_t k = 0; k < brushes[i].faces.size(); ++k)
			tasks.push_back({ i, k });
	}

	std::vector<std::string> logs(verbose ? tasks.size() : 0);
	std::atomic<size_t> nextTask{ 0 };
	std::atomic<size_t> doneTasks{ 0 };
	std::atomic<bool> finished{ false };
	constexpr size_t CHUNK = 32;

	auto worker = [&]()
		{
			std::vector<int> candidates;
			candidates.reserve(256);
			std::vector<uint32_t> stamp(brushCount, 0);
			uint32_t stampId = 0;

			for (;;)
			{
				const size_t start = nextTask.fetch_add(CHUNK);
				if (start >= tasks.size())
					break;
				const size_t end = std::min(start + CHUNK, tasks.size());
				for (size_t t = start; t < end; ++t)
				{
					std::ostringstream log;
					processFace(tasks[t].first, brushes[tasks[t].first].faces[tasks[t].second],
						candidates, stamp, stampId, log);
					if (verbose)
						logs[t] = log.str();
				}
				doneTasks += end - start;
			}
		};

	unsigned nt = threads ? threads : std::thread::hardware_concurrency();
	if (nt == 0)
		nt = 1;

	std::cout << "Solid brushes: " << std::count(isSolid.begin(), isSolid.end(), 1)
		<< " (ignored: " << ignoredEntity << " entity, " << ignoredTool << " tool/translucent, "
		<< ignoredDisp << " displacement, " << ignoredBroken << " invalid)\n";
	std::cout << "Using " << nt << " thread(s).\n";

	{
		std::vector<std::thread> pool;
		pool.reserve(nt);
		for (unsigned i = 0; i < nt; ++i)
			pool.emplace_back(worker);
		std::thread progress([&]()
			{
				using clock = std::chrono::steady_clock;
				const auto t0 = clock::now();
				const size_t total = tasks.size();
				auto draw = [&](size_t done)
					{
						const double ratio = total ? static_cast<double>(done) / total : 1.0;
						const double elapsed = std::chrono::duration<double>(clock::now() - t0).count();
						const double eta = (ratio > 0.0) ? elapsed * (1.0 - ratio) / ratio : 0.0;
						constexpr int W = 40;
						const int filled = static_cast<int>(ratio * W);
						char bar[W + 1];
						for (int i = 0; i < W; ++i) bar[i] = i < filled ? '#' : '.';
						bar[W] = 0;
						std::printf("\r[%s] %5.1f%%  %zu/%zu faces  %.1fs ecoule  ETA %.1fs   ",
							bar, ratio * 100.0, done, total, elapsed, eta);
						std::fflush(stdout);
					};
				while (!finished.load())
				{
					draw(std::min(doneTasks.load(), total));
					std::this_thread::sleep_for(std::chrono::milliseconds(200));
				}
				draw(total);
				std::printf("\n");
			});
		for (auto& th : pool)
			th.join();
		finished = true;
		progress.join();
	}

	if (verbose)
		for (const auto& s : logs)
			std::cout << s;

	std::cout << "Detected " << hiddenAtomic.load() << " hidden faces.\n";
}
