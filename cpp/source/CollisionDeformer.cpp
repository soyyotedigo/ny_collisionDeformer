#include "CollisionDeformer.h"

#include <maya/MArrayDataHandle.h>
#include <maya/MFileIO.h>
#include <maya/MFloatArray.h>
#include <maya/MFloatPoint.h>
#include <maya/MFloatPointArray.h>
#include <maya/MFloatVector.h>
#include <maya/MFloatVectorArray.h>
#include <maya/MFnCompoundAttribute.h>
#include <maya/MFnEnumAttribute.h>
#include <maya/MFnMesh.h>
#include <maya/MFnMeshData.h>
#include <maya/MFnNumericAttribute.h>
#include <maya/MFnTypedAttribute.h>
#include <maya/MFnUnitAttribute.h>
#include <maya/MIntArray.h>
#include <maya/MItGeometry.h>
#include <maya/MMatrix.h>
#include <maya/MPlug.h>
#include <maya/MPointArray.h>
#include <maya/MRampAttribute.h>
#include <maya/MTime.h>

#include "Parallel.h"

#include <algorithm>
#include <cmath>
#include <vector>

using Vec3 = CollisionDeformerNode::Vec3;

static const MTypeId TYPE_ID = MTypeId(0x0007f7c6);
static const MString TYPE_NAME = "nyCollisionDeformer";

// Vertices per parallel task: small enough to balance, large enough to amortise.
static const size_t GRAIN = 512;
// Samples of the bulge ramp, read once per evaluation so the parallel loops
// never touch the ramp attribute.
static const int RAMP_SAMPLES = 256;
// Taubin smoothing: a shrinking step followed by a slightly larger inflating one.
static const double TAUBIN_LAMBDA = 0.5;
static const double TAUBIN_MU = -0.53;
// Volume correction steps; the second removes most of the linearisation error.
static const int VOLUME_STEPS = 2;

enum CollisionModeValue { kFast = 0, kPrecise = 1 };
enum SmoothModeValue { kLaplacian = 0, kTaubin = 1 };

MTypeId CollisionDeformerNode::GetTypeId()
{
	return(TYPE_ID);
}

MString CollisionDeformerNode::GetTypeName()
{
	return(TYPE_NAME);
}

MObject CollisionDeformerNode::colliderList;
MObject CollisionDeformerNode::boundingBoxMin;
MObject CollisionDeformerNode::boundingBoxMax;
MObject CollisionDeformerNode::boundingBoxComp;
MObject CollisionDeformerNode::bulgeRamp;
MObject CollisionDeformerNode::bulgeDistance;
MObject CollisionDeformerNode::bulgeStrength;
MObject CollisionDeformerNode::smooth;
MObject CollisionDeformerNode::colliderEnable;
MObject CollisionDeformerNode::colliderStrength;
MObject CollisionDeformerNode::collisionMode;
MObject CollisionDeformerNode::collisionOffset;
MObject CollisionDeformerNode::preserveVolume;
MObject CollisionDeformerNode::smoothMode;
MObject CollisionDeformerNode::bulgeWeightList;
MObject CollisionDeformerNode::bulgeWeights;
MObject CollisionDeformerNode::smoothWeightList;
MObject CollisionDeformerNode::smoothWeights;
MObject CollisionDeformerNode::recovery;
MObject CollisionDeformerNode::startFrame;
MObject CollisionDeformerNode::currentTime;
MObject CollisionDeformerNode::bulgeAlongCollider;
MObject CollisionDeformerNode::colliderWeightList;
MObject CollisionDeformerNode::colliderWeights;
MObject CollisionDeformerNode::colliderPaintWeightList;
MObject CollisionDeformerNode::colliderPaintWeights;
MObject CollisionDeformerNode::colliderPaintIndex;

CollisionDeformerNode::CollisionDeformerNode() :
	MPxDeformerNode(){}

CollisionDeformerNode::~CollisionDeformerNode(){}

void* CollisionDeformerNode::Creator()
{
	return(new CollisionDeformerNode());
}

void CollisionDeformerNode::postConstructor()
{
	// Default bulge curve for new nodes only: a node read from a file already
	// has its own curve, and adding entries would change it.
	if (MFileIO::isReadingFile())
		return;

	MRampAttribute bulgeHandle(thisMObject(), bulgeRamp);
	MFloatArray positions;
	MFloatArray values;
	MIntArray interps;
	const float defaultPositions[] = { 0.0f, 0.25f, 1.0f };
	const float defaultValues[] = { 0.0f, 0.9f, 0.0f };
	for (int i = 0; i < 3; i++)
	{
		positions.append(defaultPositions[i]);
		values.append(defaultValues[i]);
		interps.append(MRampAttribute::kSpline);
	}
	// A new ramp attribute may start with one entry; replace it with the defaults.
	MIntArray existing;
	MFloatArray existingPositions;
	MFloatArray existingValues;
	MIntArray existingInterps;
	bulgeHandle.getEntries(existing, existingPositions, existingValues, existingInterps);
	bulgeHandle.addEntries(positions, values, interps);
	if (existing.length() > 0)
		bulgeHandle.deleteEntries(existing);
}

namespace
{
	// A per-geometry paintable map: list[geo].child[vertex], like weightList.
	void createWeightMap(const char* listName, const char* listShort,
						 const char* childName, const char* childShort,
						 MObject& listAttr, MObject& childAttr)
	{
		MFnNumericAttribute numAttr;
		childAttr = numAttr.create(childName, childShort, MFnNumericData::kFloat, 1.0);
		numAttr.setMin(0.0f);
		numAttr.setMax(1.0f);
		numAttr.setArray(true);
		numAttr.setUsesArrayDataBuilder(true);

		MFnCompoundAttribute compAttr;
		listAttr = compAttr.create(listName, listShort);
		compAttr.addChild(childAttr);
		compAttr.setArray(true);
		compAttr.setUsesArrayDataBuilder(true);
	}
}

MStatus CollisionDeformerNode::Initialize()
{
	//collider array
	MFnTypedAttribute typedAttr;
	colliderList = typedAttr.create("colliderList", "collist", MFnData::kMesh);
	typedAttr.setArray(true);
	typedAttr.setReadable(false);
	typedAttr.setDisconnectBehavior(MFnAttribute::kNothing);
	addAttribute(colliderList);

	// Bounding box inputs. Kept so existing scenes and setup scripts still
	// connect; the box is now computed from the collider mesh itself.
	MFnNumericAttribute numAttrMin;
	boundingBoxMin = numAttrMin.createPoint("boundingBoxMin", "bboxmin");
	numAttrMin.setReadable(false);
	numAttrMin.setDisconnectBehavior(MFnAttribute::kNothing);
	addAttribute(boundingBoxMin);

	MFnNumericAttribute numAttrMax;
	boundingBoxMax = numAttrMax.createPoint("boundingBoxMax", "bboxmax");
	numAttrMax.setReadable(false);
	numAttrMax.setDisconnectBehavior(MFnNumericAttribute::kNothing);
	addAttribute(boundingBoxMax);

	MFnCompoundAttribute compAttr;
	boundingBoxComp = compAttr.create("boundingBoxList", "bboxlist");
	addAttribute(boundingBoxComp);
	compAttr.addChild(boundingBoxMin);
	compAttr.addChild(boundingBoxMax);
	compAttr.setArray(true);
	compAttr.setReadable(false);
	compAttr.setDisconnectBehavior(MFnNumericAttribute::kNothing);

	//smooth
	MFnNumericAttribute numAttrSmt;
	smooth = numAttrSmt.create("smoothIterations", "smt", MFnNumericData::kInt);
	numAttrSmt.setMin(0.0);
	numAttrSmt.setMax(5.0);
	numAttrSmt.setKeyable(true);
	addAttribute(smooth);

	//bulge distance
	MFnNumericAttribute numAttrBulDist;
	bulgeDistance = numAttrBulDist.create("bulgeDistance", "buldist", MFnNumericData::kFloat);
	numAttrBulDist.setMin(0.0f);
	numAttrBulDist.setKeyable(true);
	addAttribute(bulgeDistance);

	//bulge strength
	MFnNumericAttribute numAttrBulStr;
	bulgeStrength = numAttrBulStr.create("bulgeStrength", "bulstr", MFnNumericData::kFloat);
	numAttrBulStr.setMin(0.0f);
	numAttrBulStr.setMax(10.0f);
	numAttrBulStr.setKeyable(true);
	addAttribute(bulgeStrength);

	//bulge ramp
	MRampAttribute rampAttr;
	bulgeRamp = rampAttr.createCurveRamp("bulgeRamp", "bulcrv");
	addAttribute(bulgeRamp);

	// Per collider, by colliderList index (unset elements: enabled, full strength).
	MFnNumericAttribute numAttr;
	colliderEnable = numAttr.create("colliderEnable", "colen", MFnNumericData::kBoolean, true);
	numAttr.setArray(true);
	numAttr.setUsesArrayDataBuilder(true);
	numAttr.setKeyable(true);
	addAttribute(colliderEnable);

	colliderStrength = numAttr.create("colliderStrength", "colstr", MFnNumericData::kFloat, 1.0);
	numAttr.setMin(0.0f);
	numAttr.setSoftMax(1.0f);
	numAttr.setArray(true);
	numAttr.setUsesArrayDataBuilder(true);
	numAttr.setKeyable(true);
	addAttribute(colliderStrength);

	MFnEnumAttribute enumAttr;
	collisionMode = enumAttr.create("collisionMode", "colmode", kFast);
	enumAttr.addField("Fast", kFast);
	enumAttr.addField("Precise", kPrecise);
	enumAttr.setKeyable(true);
	addAttribute(collisionMode);

	collisionOffset = numAttr.create("collisionOffset", "coloff", MFnNumericData::kFloat, 0.0);
	numAttr.setMin(0.0f);
	numAttr.setSoftMax(1.0f);
	numAttr.setKeyable(true);
	addAttribute(collisionOffset);

	preserveVolume = numAttr.create("preserveVolume", "presvol", MFnNumericData::kFloat, 0.0);
	numAttr.setMin(0.0f);
	numAttr.setMax(1.0f);
	numAttr.setKeyable(true);
	addAttribute(preserveVolume);

	smoothMode = enumAttr.create("smoothMode", "smtmode", kLaplacian);
	enumAttr.addField("Laplacian", kLaplacian);
	enumAttr.addField("Taubin (keeps volume)", kTaubin);
	enumAttr.setKeyable(true);
	addAttribute(smoothMode);

	createWeightMap("bulgeWeightList", "bwl", "bulgeWeights", "bw", bulgeWeightList, bulgeWeights);
	addAttribute(bulgeWeightList);
	createWeightMap("smoothWeightList", "swl", "smoothWeights", "sw", smoothWeightList, smoothWeights);
	addAttribute(smoothWeightList);

	// 1 = the surface follows the collider at once (no memory).
	recovery = numAttr.create("recovery", "rec", MFnNumericData::kFloat, 1.0);
	numAttr.setMin(0.0f);
	numAttr.setMax(1.0f);
	numAttr.setKeyable(true);
	addAttribute(recovery);

	startFrame = numAttr.create("startFrame", "stfr", MFnNumericData::kDouble, 1.0);
	numAttr.setKeyable(true);
	addAttribute(startFrame);

	MFnUnitAttribute unitAttr;
	currentTime = unitAttr.create("currentTime", "ctime", MFnUnitAttribute::kTime, 0.0);
	unitAttr.setKeyable(false);
	addAttribute(currentTime);

	// 0 = bulge along the vertex normal (as before); 1 = parallel to the
	// collider surface, so the squashed flesh spreads sideways instead of
	// back into the collider.
	bulgeAlongCollider = numAttr.create("bulgeAlongCollider", "bulalong", MFnNumericData::kFloat, 0.0);
	numAttr.setMin(0.0f);
	numAttr.setMax(1.0f);
	numAttr.setKeyable(true);
	addAttribute(bulgeAlongCollider);

	// Per-collider maps of the first geometry: colliderWeightList[colliderIndex]
	// .colliderWeights[vertex]. A missing element means 1 everywhere.
	createWeightMap("colliderWeightList", "cwl", "colliderWeights", "cw", colliderWeightList, colliderWeights);
	addAttribute(colliderWeightList);
	// Artisan paints one per-geometry map; the collider being painted reads
	// its weights from this buffer instead of its own map.
	createWeightMap("colliderPaintWeightList", "cpwl", "colliderPaintWeights", "cpw",
					colliderPaintWeightList, colliderPaintWeights);
	addAttribute(colliderPaintWeightList);
	colliderPaintIndex = numAttr.create("colliderPaintIndex", "cpi", MFnNumericData::kInt, -1);
	numAttr.setMin(-1);
	numAttr.setKeyable(false);
	addAttribute(colliderPaintIndex);

	const MObject inputs[] = {
		colliderList, boundingBoxMin, boundingBoxMax, boundingBoxComp, smooth,
		bulgeDistance, bulgeStrength, bulgeRamp, colliderEnable, colliderStrength,
		collisionMode, collisionOffset, preserveVolume, smoothMode,
		bulgeWeightList, bulgeWeights, smoothWeightList, smoothWeights,
		recovery, startFrame, currentTime, bulgeAlongCollider,
		colliderWeightList, colliderWeights, colliderPaintWeightList, colliderPaintWeights,
		colliderPaintIndex };
	for (const MObject& attr : inputs)
		attributeAffects(attr, outputGeom);

	return(MS::kSuccess);
}

namespace
{
	inline bool insideBox(const Vec3& p, const MPoint& lo, const MPoint& hi)
	{
		return p.x >= lo.x && p.y >= lo.y && p.z >= lo.z
			&& p.x <= hi.x && p.y <= hi.y && p.z <= hi.z;
	}

	inline double lengthOf(const Vec3& v)
	{
		return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
	}

	inline Vec3 sub(const Vec3& a, const Vec3& b)
	{
		return { a.x - b.x, a.y - b.y, a.z - b.z };
	}

	// Values of a per-geometry map (weightList-like); unset elements keep
	// their default. False when the map does not exist at all.
	bool readMap(MDataBlock& dataBlock, const MObject& listAttr, const MObject& childAttr,
				 unsigned int geoIndex, std::vector<float>& values)
	{
		MArrayDataHandle listHandle = dataBlock.inputArrayValue(listAttr);
		if (!listHandle.jumpToElement(geoIndex))
			return false;
		MArrayDataHandle mapHandle = listHandle.inputValue().child(childAttr);
		const unsigned int count = mapHandle.elementCount();
		for (unsigned int i = 0; i < count; i++)
		{
			mapHandle.jumpToArrayElement(i);
			const unsigned int v = mapHandle.elementIndex();
			if (v < values.size())
				values[v] = mapHandle.inputValue().asFloat();
		}
		return true;
	}

	// Value of a sparse array attribute element, or a default when unset.
	template <typename T, typename Get>
	T arrayValue(MDataBlock& dataBlock, const MObject& attr, unsigned int index, T fallback, Get get)
	{
		MArrayDataHandle handle = dataBlock.inputArrayValue(attr);
		if (!handle.jumpToElement(index))
			return fallback;
		return get(handle.inputValue());
	}

	std::uint64_t hashBytes(std::uint64_t h, const void* data, size_t size)
	{
		const unsigned char* bytes = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < size; i++)
		{
			h ^= bytes[i];
			h *= 1099511628211ull;
		}
		return h;
	}

	// Object-space shape signature: changes when the collider deforms, not
	// when its transform moves.
	std::uint64_t meshSignature(MFnMesh& meshFn)
	{
		const int vertexCount = meshFn.numVertices();
		const int polygonCount = meshFn.numPolygons();
		std::uint64_t h = 14695981039346656037ull;
		h = hashBytes(h, &vertexCount, sizeof(vertexCount));
		h = hashBytes(h, &polygonCount, sizeof(polygonCount));
		const float* raw = meshFn.getRawPoints(nullptr);
		if (raw)
			h = hashBytes(h, raw, sizeof(float) * 3 * (size_t)vertexCount);
		return h;
	}

	// Signed volume of a closed mesh (relative to a fixed origin, so that
	// differences between two shapes are meaningful even for open meshes).
	double meshVolume(const std::vector<Vec3>& p, const std::vector<int>& tris, const Vec3& origin)
	{
		const size_t triCount = tris.size() / 3;
		return tbb::parallel_reduce(
			tbb::blocked_range<size_t>(0, triCount, 4096), 0.0,
			[&](const tbb::blocked_range<size_t>& r, double sum)
			{
				for (size_t t = r.begin(); t != r.end(); ++t)
				{
					const Vec3 a = sub(p[tris[t * 3]], origin);
					const Vec3 b = sub(p[tris[t * 3 + 1]], origin);
					const Vec3 c = sub(p[tris[t * 3 + 2]], origin);
					sum += a.x * (b.y * c.z - b.z * c.y)
						 - a.y * (b.x * c.z - b.z * c.x)
						 + a.z * (b.x * c.y - b.y * c.x);
				}
				return sum;
			},
			[](double a, double b) { return a + b; }) / 6.0;
	}
}

CollisionDeformerNode::ColliderCache* CollisionDeformerNode::colliderFor(unsigned int logicalIndex,
																		  const MObject& meshObj)
{
	MFnMesh meshFn(meshObj);
	const std::uint64_t signature = meshSignature(meshFn);
	ColliderCache& cache = colliderCache[logicalIndex];
	if (cache.intersector && cache.signature == signature)
		return &cache;

	// Rebuild from a private copy, so the intersector never reads data that
	// Maya frees or reuses after this evaluation.
	MFnMeshData dataFn;
	MObject copy = dataFn.create();
	MFnMesh copier;
	MObject copied = copier.copy(meshObj, copy);
	// Maya fills the owner; Aztek returns a new data object and leaves the
	// owner empty.
	if (MFnMesh(copy).numVertices() == 0 && !copied.isNull())
		copy = copied;
	std::unique_ptr<MMeshIntersector> intersector(new MMeshIntersector());
	if (!intersector->create(copy, MMatrix::identity))
	{
		colliderCache.erase(logicalIndex);
		return nullptr;
	}

	MBoundingBox box;
	MFnMesh copyFn(copy);
	const float* raw = copyFn.getRawPoints(nullptr);
	const int count = copyFn.numVertices();
	for (int i = 0; i < count; i++)
		box.expand(MPoint(raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2]));

	cache.signature = signature;
	cache.meshData = copy;
	cache.intersector = std::move(intersector);
	cache.localBox = box;
	return &cache;
}

const std::vector<float>& CollisionDeformerNode::bulgeRampTable()
{
	MRampAttribute ramp(thisMObject(), bulgeRamp);
	MIntArray indexes;
	MFloatArray positions;
	MFloatArray values;
	MIntArray interps;
	ramp.getEntries(indexes, positions, values, interps);
	std::vector<float> key;
	key.reserve(positions.length() * 3);
	for (unsigned int i = 0; i < positions.length(); i++)
	{
		key.push_back(positions[i]);
		key.push_back(values[i]);
		key.push_back((float)interps[i]);
	}
	if (rampCache.table.size() != RAMP_SAMPLES + 1 || key != rampCache.key)
	{
		rampCache.table.assign(RAMP_SAMPLES + 1, 0.0f);
		for (int i = 0; i <= RAMP_SAMPLES; i++)
			ramp.getValueAtPosition((float)i / RAMP_SAMPLES, rampCache.table[i]);
		rampCache.key.swap(key);
	}
	return rampCache.table;
}

MStatus CollisionDeformerNode::deform(MDataBlock& dataBlock,
										MItGeometry& geoIter,
										const MMatrix& matrix,
										unsigned int geoIndex)
{
	const float envelopeValue = dataBlock.inputValue(envelope).asFloat();
	if (envelopeValue == 0.0f)
		return(MS::kSuccess);

	const int smoothValue = dataBlock.inputValue(smooth).asInt();
	const float bulgeStrengthValue = dataBlock.inputValue(bulgeStrength).asFloat();
	const float bulgeDistanceValue = dataBlock.inputValue(bulgeDistance).asFloat();
	const int collisionModeValue = dataBlock.inputValue(collisionMode).asShort();
	const double offsetValue = dataBlock.inputValue(collisionOffset).asFloat();
	const float preserveVolumeValue = dataBlock.inputValue(preserveVolume).asFloat();
	const int smoothModeValue = dataBlock.inputValue(smoothMode).asShort();
	const float recoveryValue = dataBlock.inputValue(recovery).asFloat();
	const double startFrameValue = dataBlock.inputValue(startFrame).asDouble();
	const double timeValue = dataBlock.inputValue(currentTime).asTime().as(MTime::uiUnit());
	const double alongValue = dataBlock.inputValue(bulgeAlongCollider).asFloat();
	const int paintIndexValue = dataBlock.inputValue(colliderPaintIndex).asInt();

	// Colliders: only connected, enabled elements count, so a disconnected
	// collider (whose last mesh stays in the attribute) stops colliding.
	struct Collider
	{
		ColliderCache* cache;
		MMatrix matrix;
		float strength;
		unsigned int logical;
		std::vector<float> map;  // per-vertex weight; empty = 1 everywhere
	};
	std::vector<Collider> colliders;
	{
		MArrayDataHandle colliderListHandle = dataBlock.inputArrayValue(colliderList);
		MPlug colliderListPlug(thisMObject(), colliderList);
		std::vector<unsigned int> live;
		for (unsigned int i = 0; i < colliderListHandle.elementCount(); i++)
		{
			colliderListHandle.jumpToArrayElement(i);
			const unsigned int logical = colliderListHandle.elementIndex();
			if (!colliderListPlug.elementByLogicalIndex(logical).isConnected())
				continue;
			MObject mesh = colliderListHandle.inputValue().asMesh();
			if (mesh.isNull())
				continue;
			live.push_back(logical);
			const bool enabled = arrayValue<bool>(dataBlock, colliderEnable, logical, true,
				[](MDataHandle h) { return h.asBool(); });
			const float strength = arrayValue<float>(dataBlock, colliderStrength, logical, 1.0f,
				[](MDataHandle h) { return h.asFloat(); });
			if (!enabled || strength == 0.0f)
				continue;
			ColliderCache* cache = colliderFor(logical, mesh);
			if (!cache)
				continue;
			// worldMesh data keeps object-space points plus the shape's world matrix.
			MMatrix colMatrix;
			MFnMeshData(mesh).getMatrix(colMatrix);
			colliders.push_back({ cache, colMatrix, strength, logical, {} });
		}
		// Forget colliders that were disconnected or removed.
		for (auto it = colliderCache.begin(); it != colliderCache.end();)
		{
			if (std::find(live.begin(), live.end(), it->first) == live.end())
				it = colliderCache.erase(it);
			else
				++it;
		}
	}
	if (colliders.empty() && recoveryValue >= 1.0f)
		return(MS::kSuccess);

	// Input mesh: all its points (smoothing needs neighbours that may lie
	// outside the deformed components) and its normals.
	MArrayDataHandle inputHandle = dataBlock.outputArrayValue(input);
	inputHandle.jumpToElement(geoIndex);
	MObject inputGeomObj = inputHandle.outputValue().child(inputGeom).asMesh();
	MFnMesh defMeshFn(inputGeomObj);
	const int vertexCount = defMeshFn.numVertices();

	MPointArray localPoints;
	defMeshFn.getPoints(localPoints, MSpace::kObject);
	MFloatVectorArray localNormals;
	defMeshFn.getVertexNormals(false, localNormals, MSpace::kObject);

	// Deformed components (all vertices, or the deformer's membership).
	std::vector<int> members;
	members.reserve(geoIter.exactCount());
	for (geoIter.reset(); !geoIter.isDone(); geoIter.next())
	{
		const int v = geoIter.index();
		if (v >= 0 && v < vertexCount)
			members.push_back(v);
	}
	const size_t memberCount = members.size();

	// Painted maps, read once. Vertices outside the membership weigh 0.
	std::vector<float> weightValues(vertexCount, 1.0f);
	readMap(dataBlock, weightList, MPxDeformerNode::weights, geoIndex, weightValues);
	{
		std::vector<unsigned char> isMember(vertexCount, 0);
		for (int v : members)
			isMember[v] = 1;
		for (int v = 0; v < vertexCount; v++)
			if (!isMember[v])
				weightValues[v] = 0.0f;
	}
	std::vector<float> bulgeMap(vertexCount, 1.0f);
	readMap(dataBlock, bulgeWeightList, bulgeWeights, geoIndex, bulgeMap);
	std::vector<float> smoothMap(vertexCount, 1.0f);
	readMap(dataBlock, smoothWeightList, smoothWeights, geoIndex, smoothMap);
	// Per-collider maps belong to the first geometry. The collider being
	// painted reads the paint buffer.
	if (geoIndex == 0)
	{
		for (Collider& collider : colliders)
		{
			std::vector<float> map(vertexCount, 1.0f);
			const bool found = (paintIndexValue >= 0 && (unsigned int)paintIndexValue == collider.logical)
				? readMap(dataBlock, colliderPaintWeightList, colliderPaintWeights, geoIndex, map)
				: readMap(dataBlock, colliderWeightList, colliderWeights, collider.logical, map);
			if (found)
				collider.map.swap(map);
		}
	}

	// World-space working copy of every vertex, and world-space normals.
	const MMatrix inverseMatrix = matrix.inverse();
	std::vector<Vec3> rest(vertexCount);
	std::vector<Vec3> normals(vertexCount);
	tbb::parallel_for(tbb::blocked_range<int>(0, vertexCount, GRAIN),
		[&](const tbb::blocked_range<int>& r)
		{
			for (int v = r.begin(); v != r.end(); ++v)
			{
				const MPoint w = localPoints[v] * matrix;
				rest[v] = { w.x, w.y, w.z };
				MVector n = MVector(localNormals[v]) * matrix;
				n.normalize();
				normals[v] = { n.x, n.y, n.z };
			}
		});
	std::vector<Vec3> world(rest);

	// Bulge falloff curve, sampled once.
	const std::vector<float>& rampTable = bulgeRampTable();

	// 1 = pushed by a collider, 2 = bulged; both get smoothed.
	std::vector<unsigned char> state(vertexCount, 0);
	// Where lost volume goes back: the bulge falloff around each contact.
	std::vector<float> volumeFalloff(vertexCount, 0.0f);
	// Direction each vertex bulges and regains volume along.
	std::vector<Vec3> pushDir(normals);
	const bool wantVolume = preserveVolumeValue > 0.0f;
	bool anyContact = false;

	for (const Collider& collider : colliders)
	{
		MMeshIntersector& intersector = *collider.cache->intersector;
		const MMatrix& colMatrix = collider.matrix;
		const MMatrix colInverse = colMatrix.inverse();
		const MMatrix normalMatrix = colInverse.transpose();
		const double strength = collider.strength;
		const float* colliderMap = collider.map.empty() ? nullptr : collider.map.data();
		auto weightOf = [&](int v)
		{
			return colliderMap ? weightValues[v] * colliderMap[v] : weightValues[v];
		};

		MBoundingBox box = collider.cache->localBox;
		box.transformUsing(colMatrix);
		const MVector pad(offsetValue, offsetValue, offsetValue);
		const MPoint lo = box.min() - pad;
		const MPoint hi = box.max() + pad;

		// Closest surface point in world space, with the outward normal and
		// the signed distance (negative inside). The sign comes from the
		// surface normal, or from ray parity in precise mode.
		struct Closest
		{
			MPoint point;
			MVector normal;
			double signedDistance;
		};
		auto closestTo = [&](const Vec3& p, MPointOnMesh& hit, Closest& out, int insideOverride)
		{
			const MPoint worldPoint(p.x, p.y, p.z);
			const MPoint localPoint = worldPoint * colInverse;
			if (!intersector.getClosestPoint(localPoint, hit))
				return false;
			const MPoint closestLocal(hit.getPoint());
			const MVector normalLocal(hit.getNormal());
			out.point = closestLocal * colMatrix;
			out.normal = (normalLocal * normalMatrix).normal();
			const double distance = worldPoint.distanceTo(out.point);
			bool inside;
			if (insideOverride >= 0)
				inside = insideOverride == 1;
			else
				inside = (localPoint - closestLocal) * normalLocal < 0.0;
			out.signedDistance = inside ? -distance : distance;
			return true;
		};

		// Direct pass: points inside the collider (or closer than the offset)
		// move onto the offset surface.
		auto pushVertex = [&](size_t k, MPointOnMesh& hit, double& localMax, int insideOverride)
		{
			const int v = members[k];
			const float w = weightOf(v);
			if (w == 0.0f)
				return;
			const Vec3 p = world[v];
			if (!insideBox(p, lo, hi))
				return;
			Closest c;
			if (!closestTo(p, hit, c, insideOverride))
				return;
			if (c.signedDistance >= offsetValue)
				return;
			localMax = std::max(localMax, offsetValue - c.signedDistance);
			const MPoint target = c.point + c.normal * offsetValue;
			const double amount = w * envelopeValue * strength;
			world[v] = { p.x + (target.x - p.x) * amount,
						 p.y + (target.y - p.y) * amount,
						 p.z + (target.z - p.z) * amount };
			state[v] = 1;
		};

		double maxDistance = 0.0;
		if (collisionModeValue == kPrecise)
		{
			// Ray parity is exact for closed colliders of any shape, but the
			// mesh ray caster is not thread safe: this pass runs serially.
			MFnMesh rayFn(collider.cache->meshData);
			MMeshIsectAccelParams accel = rayFn.autoUniformGridParams();
			const MFloatVector rayDir = MFloatVector(0.5773f, 0.5774f, 0.5775f).normal();
			MFloatPointArray hits;
			MPointOnMesh hit;
			for (size_t k = 0; k < memberCount; k++)
			{
				const int v = members[k];
				if (weightOf(v) == 0.0f || !insideBox(world[v], lo, hi))
					continue;
				const MPoint localPoint = MPoint(world[v].x, world[v].y, world[v].z) * colInverse;
				hits.clear();
				rayFn.allIntersections(MFloatPoint(localPoint), rayDir, nullptr, nullptr, false,
					MSpace::kObject, 1.0e7f, false, &accel, false, hits, nullptr, nullptr,
					nullptr, nullptr, nullptr, 1.0e-6f);
				pushVertex(k, hit, maxDistance, (hits.length() % 2) == 1 ? 1 : 0);
			}
		}
		else
		{
			maxDistance = tbb::parallel_reduce(
				tbb::blocked_range<size_t>(0, memberCount, GRAIN), 0.0,
				[&](const tbb::blocked_range<size_t>& r, double localMax)
				{
					MPointOnMesh hit;
					for (size_t k = r.begin(); k != r.end(); ++k)
						pushVertex(k, hit, localMax, -1);
					return localMax;
				},
				[](double a, double b) { return std::max(a, b); });
		}
		if (maxDistance == 0.0)
			continue;
		anyContact = true;

		// Indirect pass: around the contact, bulge outwards along the normals.
		// The same falloff marks where preserved volume goes.
		const bool bulge = bulgeStrengthValue != 0.0f;
		if (bulgeDistanceValue == 0.0f || (!bulge && !wantVolume))
			continue;
		const MVector bulgePad(bulgeDistanceValue, bulgeDistanceValue, bulgeDistanceValue);
		const MPoint bulgeLo = lo - bulgePad;
		const MPoint bulgeHi = hi + bulgePad;
		tbb::parallel_for(tbb::blocked_range<size_t>(0, memberCount, GRAIN),
			[&](const tbb::blocked_range<size_t>& r)
			{
				MPointOnMesh hit;
				for (size_t k = r.begin(); k != r.end(); ++k)
				{
					const int v = members[k];
					const float w = weightOf(v) * bulgeMap[v];
					if (w == 0.0f || state[v] == 1)
						continue;
					const Vec3 p = world[v];
					if (!insideBox(p, bulgeLo, bulgeHi))
						continue;
					Closest c;
					if (!closestTo(p, hit, c, 0))
						continue;
					const double distance = std::max(0.0, c.signedDistance - offsetValue);
					if (distance >= bulgeDistanceValue)
						continue;
					const float t = (float)(distance / bulgeDistanceValue);
					const float falloff = rampTable[(int)(t * RAMP_SAMPLES + 0.5f)] * (1.0f - t)
						* w * envelopeValue * (float)strength;
					volumeFalloff[v] = std::max(volumeFalloff[v], falloff);
					if (!bulge)
						continue;
					// Every vertex in bulge range is smoothed, even where the
					// ramp is 0 (as in earlier versions).
					state[v] = 2;
					Vec3 n = normals[v];
					if (alongValue > 0.0)
					{
						// Remove (part of) the component towards the collider.
						const double dn = n.x * c.normal.x + n.y * c.normal.y + n.z * c.normal.z;
						const Vec3 t = { n.x - alongValue * dn * c.normal.x,
										 n.y - alongValue * dn * c.normal.y,
										 n.z - alongValue * dn * c.normal.z };
						const double len = lengthOf(t);
						if (len > 1.0e-6)
							n = { t.x / len, t.y / len, t.z / len };
					}
					pushDir[v] = n;
					const double amount = maxDistance * falloff * bulgeStrengthValue;
					world[v] = { p.x + n.x * amount, p.y + n.y * amount, p.z + n.z * amount };
				}
			});
	}

	// Post-deformation smoothing of the affected points towards their
	// neighbours' current positions.
	const bool needTopology = (smoothValue > 0 && anyContact) || (wantVolume && anyContact);
	Topology* topology = nullptr;
	if (needTopology)
	{
		if (topologyCache.size() <= geoIndex)
			topologyCache.resize(geoIndex + 1);
		topology = &topologyCache[geoIndex];
		const int faceVertexCount = defMeshFn.numFaceVertices();
		if (topology->vertexCount != vertexCount || topology->faceVertexCount != faceVertexCount)
		{
			MIntArray counts;
			MIntArray polyVerts;
			defMeshFn.getVertices(counts, polyVerts);
			std::vector<std::vector<int>> lists(vertexCount);
			unsigned int start = 0;
			for (unsigned int f = 0; f < counts.length(); f++)
			{
				const unsigned int n = (unsigned int)counts[f];
				for (unsigned int k = 0; k < n; k++)
				{
					const int a = polyVerts[start + k];
					const int b = polyVerts[start + (k + 1) % n];
					lists[a].push_back(b);
					lists[b].push_back(a);
				}
				start += n;
			}
			topology->offsets.assign(vertexCount + 1, 0);
			topology->neighbours.clear();
			for (int v = 0; v < vertexCount; v++)
			{
				std::vector<int>& l = lists[v];
				std::sort(l.begin(), l.end());
				l.erase(std::unique(l.begin(), l.end()), l.end());
				topology->neighbours.insert(topology->neighbours.end(), l.begin(), l.end());
				topology->offsets[v + 1] = (int)topology->neighbours.size();
			}
			MIntArray triCounts;
			MIntArray triVerts;
			defMeshFn.getTriangles(triCounts, triVerts);
			topology->triangles.assign(triVerts.length(), 0);
			for (unsigned int i = 0; i < triVerts.length(); i++)
				topology->triangles[i] = triVerts[i];
			topology->vertexCount = vertexCount;
			topology->faceVertexCount = faceVertexCount;
		}
	}

	if (smoothValue > 0 && anyContact)
	{
		std::vector<int> affected;
		for (int v : members)
			if (state[v] != 0)
				affected.push_back(v);

		std::vector<Vec3> next(world);
		auto smoothStep = [&](double factor)
		{
			tbb::parallel_for(tbb::blocked_range<size_t>(0, affected.size(), GRAIN),
				[&](const tbb::blocked_range<size_t>& r)
				{
					for (size_t k = r.begin(); k != r.end(); ++k)
					{
						const int v = affected[k];
						const int first = topology->offsets[v];
						const int last = topology->offsets[v + 1];
						if (first == last)
							continue;
						Vec3 avg = { 0.0, 0.0, 0.0 };
						for (int e = first; e < last; e++)
						{
							const Vec3& q = world[topology->neighbours[e]];
							avg.x += q.x; avg.y += q.y; avg.z += q.z;
						}
						const double inv = 1.0 / (last - first);
						const double f = factor * envelopeValue * weightValues[v] * smoothMap[v];
						const Vec3& p = world[v];
						next[v] = { p.x + (avg.x * inv - p.x) * f,
									p.y + (avg.y * inv - p.y) * f,
									p.z + (avg.z * inv - p.z) * f };
					}
				});
			for (int v : affected)
				world[v] = next[v];
		};
		for (int iteration = 0; iteration < smoothValue; iteration++)
		{
			if (smoothModeValue == kTaubin)
			{
				smoothStep(TAUBIN_LAMBDA);
				smoothStep(TAUBIN_MU);
			}
			else
			{
				smoothStep(TAUBIN_LAMBDA);
			}
		}
	}

	// Volume preservation: push the falloff region along the normals until
	// the mesh gets back the volume the collision took. Offsetting vertex v by
	// s * f_v changes the volume by about s * sum(area_v * f_v).
	std::vector<unsigned char> volumeTouched;
	if (wantVolume && anyContact && topology && !topology->triangles.empty())
	{
		// No bulge distance: spread the volume over every free vertex.
		bool anyRegion = false;
		for (int v : members)
			if (volumeFalloff[v] > 0.0f) { anyRegion = true; break; }
		if (!anyRegion)
			for (int v : members)
				if (state[v] != 1)
					volumeFalloff[v] = weightValues[v] * bulgeMap[v] * envelopeValue;

		const std::vector<int>& tris = topology->triangles;
		Vec3 origin = { 0.0, 0.0, 0.0 };
		for (const Vec3& p : rest)
		{
			origin.x += p.x; origin.y += p.y; origin.z += p.z;
		}
		if (vertexCount > 0)
		{
			origin.x /= vertexCount; origin.y /= vertexCount; origin.z /= vertexCount;
		}
		const double restVolume = meshVolume(rest, tris, origin);
		volumeTouched.assign(vertexCount, 0);
		for (int step = 0; step < VOLUME_STEPS; step++)
		{
			const double lost = restVolume - meshVolume(world, tris, origin);
			// Vertex areas (a third of each adjacent triangle) of the current shape.
			std::vector<double> area(vertexCount, 0.0);
			for (size_t t = 0; t + 2 < tris.size(); t += 3)
			{
				const Vec3& a = world[tris[t]];
				const Vec3& b = world[tris[t + 1]];
				const Vec3& c = world[tris[t + 2]];
				const Vec3 ab = sub(b, a);
				const Vec3 ac = sub(c, a);
				const Vec3 cr = { ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z, ab.x * ac.y - ab.y * ac.x };
				const double third = lengthOf(cr) / 6.0;
				area[tris[t]] += third;
				area[tris[t + 1]] += third;
				area[tris[t + 2]] += third;
			}
			// Moving along pushDir changes the volume by its normal component;
			// floored so nearly tangent directions do not blow up the step.
			double capacity = 0.0;
			for (int v : members)
			{
				if (volumeFalloff[v] == 0.0f)
					continue;
				const Vec3& d = pushDir[v];
				const Vec3& n = normals[v];
				const double along = std::max(0.25, d.x * n.x + d.y * n.y + d.z * n.z);
				capacity += area[v] * volumeFalloff[v] * along;
			}
			if (capacity <= 0.0)
				break;
			// Volume and vertex normals flip sign together on a mesh with
			// reversed faces, so this holds for either orientation.
			const double s = preserveVolumeValue * lost / capacity;
			for (int v : members)
			{
				const float f = volumeFalloff[v];
				if (f == 0.0f)
					continue;
				const Vec3& n = pushDir[v];
				const double amount = s * f;
				world[v].x += n.x * amount;
				world[v].y += n.y * amount;
				world[v].z += n.z * amount;
				volumeTouched[v] = 1;
			}
		}
	}

	// Elastic recovery: dents appear at once but return to rest gradually.
	// Needs currentTime connected to time1.outTime. The memory starts at
	// startFrame and resets whenever time goes backwards.
	bool recoveryActive = false;
	if (recoveryValue < 1.0f)
	{
		if (recoveryCache.size() <= geoIndex)
			recoveryCache.resize(geoIndex + 1);
		RecoveryState& rs = recoveryCache[geoIndex];
		if (rs.vertexCount != vertexCount)
		{
			rs = RecoveryState();
			rs.vertexCount = vertexCount;
		}

		std::vector<Vec3> target(vertexCount);
		for (int v = 0; v < vertexCount; v++)
			target[v] = sub(world[v], rest[v]);

		// Previous frame's result: the last one, or the one before it when
		// the same frame is evaluated again.
		const std::vector<Vec3>* previous = nullptr;
		double dt = 0.0;
		// Any step forward eases back by the frames elapsed, so dropped
		// playback frames do not pop the dent away; going back resets.
		if (rs.hasLast && timeValue > rs.lastTime)
		{
			previous = &rs.last;
			dt = timeValue - rs.lastTime;
		}
		else if (rs.hasLast && timeValue == rs.lastTime && rs.hasBefore)
		{
			previous = &rs.before;
			dt = timeValue - rs.beforeTime;
		}

		std::vector<Vec3> result(target);
		if (previous && timeValue > startFrameValue)
		{
			const double keep = std::pow(1.0 - (double)recoveryValue, dt);
			tbb::parallel_for(tbb::blocked_range<int>(0, vertexCount, GRAIN),
				[&](const tbb::blocked_range<int>& r)
				{
					for (int v = r.begin(); v != r.end(); ++v)
					{
						const Vec3& prev = (*previous)[v];
						const Vec3& t = target[v];
						// Pushing deeper follows at once; letting go eases back.
						if (lengthOf(t) >= lengthOf(prev))
							continue;
						result[v] = { t.x + (prev.x - t.x) * keep,
									  t.y + (prev.y - t.y) * keep,
									  t.z + (prev.z - t.z) * keep };
					}
				});
		}

		if (!(rs.hasLast && timeValue == rs.lastTime))
		{
			rs.before.swap(rs.last);
			rs.beforeTime = rs.lastTime;
			rs.hasBefore = rs.hasLast;
		}
		rs.last = result;
		rs.lastTime = timeValue;
		rs.hasLast = true;

		for (int v = 0; v < vertexCount; v++)
			world[v] = { rest[v].x + result[v].x, rest[v].y + result[v].y, rest[v].z + result[v].z };
		recoveryActive = true;
	}

	// Write back in local space, in the iterator's order.
	MPointArray output;
	output.setLength((unsigned int)memberCount);
	tbb::parallel_for(tbb::blocked_range<size_t>(0, memberCount, GRAIN),
		[&](const tbb::blocked_range<size_t>& r)
		{
			for (size_t k = r.begin(); k != r.end(); ++k)
			{
				const int v = members[k];
				const bool moved = state[v] != 0 || recoveryActive
					|| (!volumeTouched.empty() && volumeTouched[v]);
				if (!moved)
				{
					output[(unsigned int)k] = localPoints[v];
					continue;
				}
				const Vec3& p = world[v];
				output[(unsigned int)k] = MPoint(p.x, p.y, p.z) * inverseMatrix;
			}
		});
	geoIter.setAllPositions(output);

	return(MS::kSuccess);
}
