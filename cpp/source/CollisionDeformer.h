#pragma once

#include <maya/MBoundingBox.h>
#include <maya/MMeshIntersector.h>
#include <maya/MObject.h>
#include <maya/MPxDeformerNode.h>

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

class CollisionDeformerNode : public MPxDeformerNode
{
public:
	CollisionDeformerNode();
	~CollisionDeformerNode() override;

	void postConstructor() override;
	MStatus deform(MDataBlock& dataBlock,
					MItGeometry& geoIter,
					const MMatrix& matrix,
					unsigned int geoIndex) override;

	static void* Creator();
	static MStatus Initialize();
	static MTypeId GetTypeId();
	static MString GetTypeName();

	struct Vec3
	{
		double x, y, z;
	};

private:
	// Topology of a deformed mesh, rebuilt only when it changes.
	struct Topology
	{
		int vertexCount = -1;
		int faceVertexCount = -1;
		std::vector<int> offsets;    // neighbours of v are neighbours[offsets[v] .. offsets[v+1])
		std::vector<int> neighbours;
		std::vector<int> triangles;  // 3 vertex ids per triangle
	};

	// A collider's closest-point structure, kept while its object-space
	// shape does not change (moving its transform does not rebuild it).
	struct ColliderCache
	{
		std::uint64_t signature = 0;
		MObject meshData;            // private copy the intersector reads from
		std::unique_ptr<MMeshIntersector> intersector;
		MBoundingBox localBox;
	};

	// Displacements of the previous frames, for the elastic recovery.
	struct RecoveryState
	{
		int vertexCount = -1;
		double lastTime = 0.0;
		bool hasLast = false;
		bool hasBefore = false;
		double beforeTime = 0.0;
		std::vector<Vec3> last;      // result at lastTime
		std::vector<Vec3> before;    // result at the frame before lastTime
	};

	ColliderCache* colliderFor(unsigned int logicalIndex, const MObject& meshObj);

	std::vector<Topology> topologyCache;       // per geoIndex
	std::vector<RecoveryState> recoveryCache;  // per geoIndex
	std::map<unsigned int, ColliderCache> colliderCache;  // per colliderList index

	// Bulge ramp sampled into a table, resampled only when its entries change:
	// Aztek reads the ramp through the scene on every sample.
	struct RampCache
	{
		std::vector<float> key;    // positions, values and interpolations
		std::vector<float> table;  // RAMP_SAMPLES + 1 samples
	};
	RampCache rampCache;
	const std::vector<float>& bulgeRampTable();

	static MObject colliderList;
	static MObject boundingBoxMin;
	static MObject boundingBoxMax;
	static MObject boundingBoxComp;
	static MObject bulgeRamp;
	static MObject bulgeDistance;
	static MObject bulgeStrength;
	static MObject smooth;

	// Added in 3.0. Every default leaves the deformation as it was.
	static MObject colliderEnable;
	static MObject colliderStrength;
	static MObject collisionMode;
	static MObject collisionOffset;
	static MObject preserveVolume;
	static MObject smoothMode;
	static MObject bulgeWeightList;
	static MObject bulgeWeights;
	static MObject smoothWeightList;
	static MObject smoothWeights;
	static MObject recovery;
	static MObject startFrame;
	static MObject currentTime;

	// Added in 3.1. Defaults leave the deformation as it was.
	static MObject bulgeAlongCollider;      // 0 = bulge along the normal, 1 = parallel to the collider
	static MObject colliderWeightList;      // colliderWeightList[collider].colliderWeights[vertex]
	static MObject colliderWeights;
	static MObject colliderPaintWeightList; // paint buffer, per geometry like weightList
	static MObject colliderPaintWeights;
	static MObject colliderPaintIndex;      // collider whose map is in the buffer, -1 = none
};
