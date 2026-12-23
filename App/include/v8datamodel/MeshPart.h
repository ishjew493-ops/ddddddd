/* MeshPart (compat) - block part that displays a mesh via an internal SpecialMesh */

#pragma once

#include "V8DataModel/BasicPartInstance.h"
#include "Util/MeshId.h"
#include "Util/TextureId.h"
#include "Util/G3DCore.h"

namespace RBX {

class SpecialShape;

extern const char* const sMeshPart;

class MeshPart
	: public DescribedCreatable<MeshPart, BasicPartInstance, sMeshPart>
{
private:
	typedef DescribedCreatable<MeshPart, BasicPartInstance, sMeshPart> Super;

	MeshId meshId;
	TextureId textureId;
	Vector3 initialSize;
	shared_ptr<SpecialShape> shape;

	void updateShape();

public:
	MeshPart();
	~MeshPart();

	const MeshId& getMeshId() const { return meshId; }
	void setMeshId(const MeshId& value);

	const TextureId& getTextureId() const { return textureId; }
	void setTextureId(const TextureId& value);

	const Vector3& getInitialSize() const { return initialSize; }
	void setInitialSize(const Vector3& value);

	/*override*/ virtual void setPartSizeUi(const Vector3& uiSize);
	/*override*/ virtual void setPartSizeXml(const Vector3& rbxSize);
};

} // namespace
