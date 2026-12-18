#include "BVH.h"
#include <algorithm>
#include <limits>

void BVH::Build(const std::vector<Brush>& brushes)
{
	if (brushes.empty()) {
		root = nullptr;
		return;
	}

	// Build AABB for each brush
	std::vector<AABB> bounds;
	bounds.reserve(brushes.size());

	for (const auto& brush : brushes) {
		bounds.push_back(AABB(brush.min, brush.max));
	}

	// Create indices array
	std::vector<int> indices(brushes.size());
	for (int i = 0; i < static_cast<int>(brushes.size()); ++i) {
		indices[i] = i;
	}

	// Build tree recursively
	root = BuildRecursive(indices, bounds, 0, static_cast<int>(indices.size()), 0);
}

std::unique_ptr<BVHNode> BVH::BuildRecursive(std::vector<int>& indices,
											  const std::vector<AABB>& bounds,
											  int start, int end, int depth)
{
	auto node = std::make_unique<BVHNode>();

	// Compute bounds for this node
	node->bounds = bounds[indices[start]];
	for (int i = start + 1; i < end; ++i) {
		node->bounds = AABB::Union(node->bounds, bounds[indices[i]]);
	}

	int count = end - start;

	// Leaf node threshold
	const int MAX_LEAF_SIZE = 4;

	if (count <= MAX_LEAF_SIZE) {
		// Create leaf
		node->brushIndices.reserve(count);
		for (int i = start; i < end; ++i) {
			node->brushIndices.push_back(indices[i]);
		}
		return node;
	}

	// Choose split axis (cycle through axes based on depth)
	int axis = depth % 3;

	// Sort primitives along chosen axis
	std::sort(indices.begin() + start, indices.begin() + end,
			  [&bounds, axis](int a, int b) {
				  Vec3 centerA = bounds[a].Center();
				  Vec3 centerB = bounds[b].Center();

				  if (axis == 0) return centerA.x < centerB.x;
				  if (axis == 1) return centerA.y < centerB.y;
				  return centerA.z < centerB.z;
			  });

	// Split in the middle
	int mid = start + count / 2;

	// Build children recursively
	node->left = BuildRecursive(indices, bounds, start, mid, depth + 1);
	node->right = BuildRecursive(indices, bounds, mid, end, depth + 1);

	return node;
}

void BVH::QueryIntersecting(const AABB& queryBox, std::vector<int>& outIndices) const
{
	outIndices.clear();

	if (!root)
		return;

	QueryRecursive(root.get(), queryBox, outIndices);
}

void BVH::QueryRecursive(const BVHNode* node, const AABB& queryBox, std::vector<int>& outIndices) const
{
	if (!node)
		return;

	// Early out if query box doesn't intersect node bounds
	if (!node->bounds.Intersects(queryBox))
		return;

	if (node->IsLeaf()) {
		// Add all primitives in this leaf
		for (int idx : node->brushIndices) {
			outIndices.push_back(idx);
		}
		return;
	}

	// Recurse into children
	QueryRecursive(node->left.get(), queryBox, outIndices);
	QueryRecursive(node->right.get(), queryBox, outIndices);
}

void BVH::QueryPoint(const Vec3& point, std::vector<int>& outIndices) const
{
	outIndices.clear();

	if (!root)
		return;

	QueryPointRecursive(root.get(), point, outIndices);
}

void BVH::QueryPointRecursive(const BVHNode* node, const Vec3& point, std::vector<int>& outIndices) const
{
	if (!node)
		return;

	// Early out if point not in node bounds
	if (!node->bounds.Contains(point))
		return;

	if (node->IsLeaf()) {
		// Add all primitives in this leaf
		for (int idx : node->brushIndices) {
			outIndices.push_back(idx);
		}
		return;
	}

	// Recurse into children
	QueryPointRecursive(node->left.get(), point, outIndices);
	QueryPointRecursive(node->right.get(), point, outIndices);
}
