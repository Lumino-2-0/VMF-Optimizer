#include "Geometry.h"
#include <algorithm>
#include <cmath>

bool IsPointInsideConvexBrush(const Brush& brush, const Vec3& point, double eps)
{
    if (brush.faces.empty())
        return false;

    // For a convex brush, if the point is on the "inside" side of all face planes,
    // then it's inside the brush. Face normals in Source point OUTWARD from solid.
    // So for a point to be inside: dot(point - planePoint, normal) < 0 for all faces.

    for (const Face& face : brush.faces)
    {
        std::vector<Vec3> pts;
        if (!face.vertices.empty())
            pts = face.vertices;
        else
            pts = { face.p1, face.p2, face.p3 };

        if (pts.size() < 3)
            continue;

        const Vec3 n = Normalize(face.normal);
        if (Length(n) < 1e-9)
            continue;

        // Distance from point to plane
        const double dist = Dot(point - pts[0], n);

        // If point is significantly in front of (outside) any face, it's not inside brush
        if (dist > eps)
            return false;
    }

    return true;
}

bool RayPlaneIntersection(const Vec3& rayOrigin, const Vec3& rayDir,
                          const Vec3& planePoint, const Vec3& planeNormal,
                          double& t, Vec3& intersection)
{
    const double denom = Dot(rayDir, planeNormal);

    // Ray parallel to plane
    if (std::fabs(denom) < 1e-9)
        return false;

    t = Dot(planePoint - rayOrigin, planeNormal) / denom;

    // Intersection behind ray origin
    if (t < 0.0)
        return false;

    intersection = rayOrigin + rayDir * t;
    return true;
}

bool AreFacesCoplanar(const Face& faceA, const Face& faceB, double distEps)
{
    const Vec3 nA = Normalize(faceA.normal);
    const Vec3 nB = Normalize(faceB.normal);

    if (Length(nA) < 1e-9 || Length(nB) < 1e-9)
        return false;

    // Normals must be opposite (facing each other) or same direction
    const double dotNormals = Dot(nA, nB);
    if (std::fabs(dotNormals) < 0.999) // ~2.5 degrees tolerance
        return false;

    // Check distance between planes
    std::vector<Vec3> ptsA;
    if (!faceA.vertices.empty())
        ptsA = faceA.vertices;
    else
        ptsA = { faceA.p1, faceA.p2, faceA.p3 };

    std::vector<Vec3> ptsB;
    if (!faceB.vertices.empty())
        ptsB = faceB.vertices;
    else
        ptsB = { faceB.p1, faceB.p2, faceB.p3 };

    if (ptsA.empty() || ptsB.empty())
        return false;

    // Distance from a point on B to plane of A
    const double dist = std::fabs(Dot(ptsB[0] - ptsA[0], nA));

    return dist < distEps;
}

double PolygonArea(const std::vector<Vec3>& vertices, const Vec3& normal)
{
    if (vertices.size() < 3)
        return 0.0;

    // Use shoelace formula in 3D (project to best plane)
    double area = 0.0;
    const Vec3 n = Normalize(normal);

    for (size_t i = 0; i < vertices.size(); ++i)
    {
        const Vec3& v1 = vertices[i];
        const Vec3& v2 = vertices[(i + 1) % vertices.size()];

        Vec3 cross = Cross(v1, v2);
        area += Dot(cross, n);
    }

    return std::fabs(area) * 0.5;
}

static std::vector<Vec3> ClipPolygonByPlane(const std::vector<Vec3>& poly, const Vec3& n, double d)
{
	std::vector<Vec3> out;
	const size_t cnt = poly.size();
	for (size_t k = 0; k < cnt; ++k)
	{
		const Vec3& a = poly[k];
		const Vec3& b = poly[(k + 1) % cnt];
		const double da = Dot(n, a) - d;
		const double db = Dot(n, b) - d;
		const bool ina = da <= 1e-6;
		const bool inb = db <= 1e-6;

		if (ina)
			out.push_back(a);

		if (ina != inb)
		{
			const double t = da / (da - db);
			out.push_back(a + (b - a) * t);
		}
	}
	return out;
}

void BuildBrushPolygons(Brush& brush)
{
	brush.planes.clear();

	std::vector<Vec3> cloud;
	cloud.reserve(brush.faces.size() * 3);
	for (const Face& f : brush.faces)
	{
		cloud.push_back(f.p1);
		cloud.push_back(f.p2);
		cloud.push_back(f.p3);
	}

	std::vector<Plane> planes(brush.faces.size());
	std::vector<char> valid(brush.faces.size(), 0);

	for (size_t i = 0; i < brush.faces.size(); ++i)
	{
		const Face& f = brush.faces[i];
		Vec3 n = Normalize(Cross(f.p2 - f.p1, f.p3 - f.p1));
		if (Length(n) < 1e-9)
			continue;

		const double d0 = Dot(n, f.p1);
		int pos = 0, neg = 0;
		for (const Vec3& p : cloud)
		{
			const double s = Dot(n, p) - d0;
			if (s > 0.01) ++pos;
			else if (s < -0.01) ++neg;
		}

		if (pos > neg)
			n = n * -1.0;

		planes[i].n = n;
		planes[i].d = Dot(n, f.p1);
		valid[i] = 1;
		brush.planes.push_back(planes[i]);
	}

	const double BIG = 1.0e5;

	for (size_t i = 0; i < brush.faces.size(); ++i)
	{
		if (!valid[i])
			continue;

		Face& f = brush.faces[i];
		const Vec3 n = planes[i].n;

		const Vec3 ref = (std::fabs(n.z) < 0.9) ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
		const Vec3 u = Normalize(Cross(n, ref));
		const Vec3 v = Normalize(Cross(n, u));
		const Vec3 c = n * planes[i].d;

		std::vector<Vec3> poly = {
			c + u * BIG + v * BIG,
			c - u * BIG + v * BIG,
			c - u * BIG - v * BIG,
			c + u * BIG - v * BIG
		};

		for (size_t j = 0; j < brush.faces.size() && !poly.empty(); ++j)
		{
			if (j == i || !valid[j])
				continue;
			poly = ClipPolygonByPlane(poly, planes[j].n, planes[j].d);
		}

		std::vector<Vec3> clean;
		for (const Vec3& p : poly)
		{
			if (clean.empty() || Length(p - clean.back()) > 1e-4)
				clean.push_back(p);
		}
		if (clean.size() > 1 && Length(clean.front() - clean.back()) <= 1e-4)
			clean.pop_back();

		f.normal = n;
		if (clean.size() >= 3)
		{
			f.vertices = clean;
			Vec3 ctr{ 0, 0, 0 };
			for (const Vec3& p : clean)
				ctr = ctr + p;
			f.center = ctr * (1.0 / static_cast<double>(clean.size()));
			f.ComputeBounds();
		}
	}
}
