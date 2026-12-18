#include "../src/Geometry.h"
#include "../src/Visibility.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace
{
	Brush Box(int id, double x0, double x1, double y0, double y1, double z0, double z1)
	{
		Brush brush;
		brush.id = id;
		const Vec3 points[6][3] = {
			{{x0,y0,z0}, {x0,y1,z0}, {x0,y1,z1}},
			{{x1,y0,z0}, {x1,y1,z0}, {x1,y1,z1}},
			{{x0,y0,z0}, {x1,y0,z0}, {x1,y0,z1}},
			{{x0,y1,z0}, {x1,y1,z0}, {x1,y1,z1}},
			{{x0,y0,z0}, {x1,y0,z0}, {x1,y1,z0}},
			{{x0,y0,z1}, {x1,y0,z1}, {x1,y1,z1}}
		};
		for (const auto& p : points)
		{
			Face face;
			face.p1 = p[0]; face.p2 = p[1]; face.p3 = p[2];
			face.material = "BRICK/BRICK";
			brush.faces.push_back(face);
		}
		BuildBrushPolygons(brush);
		brush.ComputeAABB();
		return brush;
	}

	void Check(const std::string& name, std::vector<Brush> brushes, bool expectedHidden)
	{
		Visibility::DetectHiddenFaces(brushes, false, 1);
		const bool hidden = brushes[0].faces[1].hidden;
		if (hidden != expectedHidden)
		{
			std::cerr << name << ": expected hidden=" << expectedHidden << ", got " << hidden << '\n';
			std::exit(1);
		}
		std::cout << "PASS " << name << '\n';
	}
}

int main()
{
	const Brush target = Box(0, -4, 0, 0, 100, 0, 100);
	Check("uncovered", {target}, false);
	Check("fully covered", {target, Box(1, 0, 4, 0, 100, 0, 100)}, true);
	Check("covered by two brushes", {target, Box(1, 0, 4, 0, 50, 0, 100),
		Box(2, 0, 4, 50, 100, 0, 100)}, true);
	Check("one-unit edge strip", {target, Box(1, 0, 4, 0, 99, 0, 100)}, false);
	const Brush longFace = Box(0, -4, 0, 0, 1000, 0, 100);
	Check("one-unit strip on long face", {longFace, Box(1, 0, 4, 0, 1000, 1, 100)}, false);
	Check("one-unit interior gap", {target, Box(1, 0, 4, 0, 49.5, 0, 100),
		Box(2, 0, 4, 50.5, 100, 0, 100)}, false);
	Check("gap in front of face", {target, Box(1, 0.1, 4, 0, 100, 0, 100)}, false);
	Check("small gap in front of face", {target, Box(1, 0.000001, 4, 0, 100, 0, 100)}, false);
	Check("small interior gap", {target, Box(1, 0, 4, 0, 49.999, 0, 100),
		Box(2, 0, 4, 50.001, 100, 0, 100)}, false);
	const Brush thin = Box(0, -4, 0, 0, 1, 0, 100);
	Check("thin face covered", {thin, Box(1, 0, 4, 0, 1, 0, 100)}, true);
	Check("thin face partially covered", {thin, Box(1, 0, 4, 0, 0.9, 0, 100)}, false);
	return 0;
}
