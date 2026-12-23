/* MeshPart (compat) - block part that displays a mesh via an internal SpecialMesh */
#include "stdafx.h"

#include "V8DataModel/MeshPart.h"
#include "V8DataModel/SpecialMesh.h"

namespace RBX {

const char* const sMeshPart = "MeshPart";

REFLECTION_BEGIN();
static Reflection::PropDescriptor<MeshPart, MeshId> desc_meshPartMeshId("MeshID", category_Data, &MeshPart::getMeshId, &MeshPart::setMeshId);
static Reflection::PropDescriptor<MeshPart, TextureId> desc_meshPartTextureId("TextureID", category_Data, &MeshPart::getTextureId, &MeshPart::setTextureId);
static Reflection::PropDescriptor<MeshPart, Vector3> desc_meshPartInitialSize("InitialSize", category_Data, &MeshPart::getInitialSize, &MeshPart::setInitialSize);
REFLECTION_END();

MeshPart::MeshPart()
	: initialSize(0, 0, 0)
{
	setName(sMeshPart);
}

MeshPart::~MeshPart()
{
}

void MeshPart::updateShape()
{
	if (!shape)
	{
		shape = Creatable<Instance>::create<SpecialShape>();
		shape->setName("MeshPartShape");
		shape->setMeshType(SpecialShape::FILE_MESH);
		shape->setParent(this);
	}
	shape->setMeshId(meshId);
	shape->setTextureId(textureId);

	Vector3 s(1, 1, 1);
	if (initialSize.x > 0.0001f && initialSize.y > 0.0001f && initialSize.z > 0.0001f)
	{
		Vector3 sz = getPartSizeUi();
		s = Vector3(sz.x / initialSize.x, sz.y / initialSize.y, sz.z / initialSize.z);
	}
	shape->setScale(s);
	const std::string& partName = getName();
	static const char* const bodyParts[] = {
		"Head", "UpperTorso", "LowerTorso",
		"LeftUpperArm", "LeftLowerArm", "LeftHand",
		"RightUpperArm", "RightLowerArm", "RightHand"
	};
	for (const char* name : bodyParts)
	{
		if (partName == name)
		{
			setCanCollide(false);
			break;
		}
	}
}

void MeshPart::setMeshId(const MeshId& value)
{
	if (meshId != value)
	{
		meshId = value;
		raisePropertyChanged(desc_meshPartMeshId);
		updateShape();
	}
}

void MeshPart::setTextureId(const TextureId& value)
{
	if (textureId != value)
	{
		textureId = value;
		raisePropertyChanged(desc_meshPartTextureId);
		updateShape();
	}
}

void MeshPart::setInitialSize(const Vector3& value)
{
	if (initialSize != value)
	{
		initialSize = value;
		raisePropertyChanged(desc_meshPartInitialSize);
		updateShape();
	}
}

void MeshPart::setPartSizeUi(const Vector3& uiSize)
{
	Super::setPartSizeUi(uiSize);
	if (shape) updateShape();
}

void MeshPart::setPartSizeXml(const Vector3& rbxSize)
{
	Super::setPartSizeXml(rbxSize);
	if (shape) updateShape();
}

} // namespace
