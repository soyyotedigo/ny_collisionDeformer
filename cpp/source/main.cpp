#include <maya/MFileObject.h>
#include <maya/MFnPlugin.h>
#include <maya/MGlobal.h>
#include <maya/MPxNode.h>

#include "CollisionDeformer.h"

//AUTHOR = Nazmi Yazici
//EMAIL = nazmiprinter@gmail.com
//WEBSITE = nazmiprinter.com
//DATE = 03 / 12 / 2021

static const char* PAINTABLE_MAPS[] = { "weights", "bulgeWeights", "smoothWeights", "colliderPaintWeights" };

// Source nyCollision_procs.mel from the plug-in's own folder (../scripts),
// falling back to the script path. Returns false when it cannot be found.
static bool sourceProcs(const MFnPlugin& pluginFn)
{
	MFileObject file;
	file.setRawFullName(pluginFn.loadPath() + "/../scripts/nyCollision_procs.mel");
	if (file.exists())
	{
		MString path = file.resolvedFullName();
		if (MGlobal::executeCommand("source \"" + path + "\"", false, false))
			return true;
	}
	return (bool)MGlobal::executeCommand("source nyCollision_procs", false, false);
}

MStatus initializePlugin(MObject pluginObj)
{
	MFnPlugin pluginFn(pluginObj, "Nazmi 'printer' Yazici", "3.2.0", "Any");

	MStatus status = pluginFn.registerNode(CollisionDeformerNode::GetTypeName(),
									CollisionDeformerNode::GetTypeId(),
									CollisionDeformerNode::Creator,
									CollisionDeformerNode::Initialize,
									MPxNode::kDeformerNode);
	if (!status)
	{
		// Usually the Python version (ny_collisionDeformer.py) is loaded and
		// already owns this node type.
		MGlobal::displayError("nyCollisionDeformer: could not register the node type. "
			"Unload any other plug-in that defines nyCollisionDeformer (such as ny_collisionDeformer.py) first.");
		return(status);
	}

	for (const char* map : PAINTABLE_MAPS)
		MGlobal::executeCommand(MString("makePaintable -attrType multiFloat -sm deformer nyCollisionDeformer ") + map + ";");

	if (sourceProcs(pluginFn))
	{
		// Deform menu entries; Maya runs these only in interactive sessions.
		pluginFn.registerUI("nyCollision_addMenus", "nyCollision_removeMenus");
	}
	else
	{
		MGlobal::displayWarning("nyCollisionDeformer: nyCollision_procs.mel not found next to the plug-in "
			"or on the script path; the Deform menu entries and the Attribute Editor layout are unavailable.");
	}

	return(MS::kSuccess);
}

MStatus uninitializePlugin(MObject pluginObj)
{
	MFnPlugin pluginFn(pluginObj);
	for (const char* map : PAINTABLE_MAPS)
		MGlobal::executeCommand(MString("makePaintable -remove nyCollisionDeformer ") + map + ";");
	pluginFn.deregisterNode(CollisionDeformerNode::GetTypeId());

	return(MS::kSuccess);
}
