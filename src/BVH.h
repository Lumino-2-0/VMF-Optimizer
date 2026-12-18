#pragma once
#include "Geometry.h"
#include <vector>
#include <memory>

// Axis-Aligned Bounding Box
struct AABB {
	Vec3 min;
	Vec3 max;

	AABB() : min(0, 0, 0), max(0, 0, 0) {}
	AABB(const Vec3& mn, const Vec3& mx) : min(mn), max(mx) {}

	bool Intersects(const AABB& other) const {
		return !(max.x < other.min.x || min.x > other.max.x ||
				 max.y < other.min.y || min.y > other.max.y ||
				 max.z < other.min.z || min.z > other.max.z);
	}

	bool Contains(const Vec3& point, double eps = 1e-6) const {
		return point.x >= min.x - eps && point.x <= max.x + eps &&
			   point.y >= min.y - eps && point.y <= max.y + eps &&
			   point.z >= min.z - eps && point.z <= max.z + eps;
	}

	double SurfaceArea() const {
		double dx = max.x - min.x;
		double dy = max.y - min.y;
		double dz = max.z - min.z;
		return 2.0 * (dx * dy + dy * dz + dz * dx);
	}

	Vec3 Center() const {
		return Vec3((min.x + max.x) * 0.5, (min.y + max.y) * 0.5, (min.z + max.z) * 0.5);
	}

	static AABB Union(const AABB& a, const AABB& b) {
		return AABB(
			Vec3(std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)),
			Vec3(std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z))
		);
	}
};

// BVH Node
struct BVHNode {
	AABB bounds;
	std::unique_ptr<BVHNode> left;
	std::unique_ptr<BVHNode> right;

	// Leaf data: indices into brush array
	std::vector<int> brushIndices;

	bool IsLeaf() const { return left == nullptr && right == nullptr; }
};

// BVH Tree for spatial acceleration
class BVH {
public:
	BVH() = default;

	// Build BVH from brushes
	void Build(const std::vector<Brush>& brushes);

	// Query: find all brushes whose AABB intersects with the given AABB
	void QueryIntersecting(const AABB& queryBox, std::vector<int>& outIndices) const;

	// Query: find all brushes that might contain the given point
	void QueryPoint(const Vec3& point, std::vector<int>& outIndices) const;

private:
	std::unique_ptr<BVHNode> root;

	// Recursive build
	std::unique_ptr<BVHNode> BuildRecursive(std::vector<int>& indices, 
											const std::vector<AABB>& bounds,
											int start, int end, int depth);

	// Recursive query
	void QueryRecursive(const BVHNode* node, const AABB& queryBox, std::vector<int>& outIndices) const;
	void QueryPointRecursive(const BVHNode* node, const Vec3& point, std::vector<int>& outIndices) const;
};
