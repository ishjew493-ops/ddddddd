#include "stdafx.h"

#include "V8DataModel/UIStubs.h"
#include "Util/Color.h"

namespace RBX
{
	const char* const sUIListLayout = "UIListLayout";
	const char* const sUICorner = "UICorner";
	const char* const sUIPadding = "UIPadding";

	static Reflection::PropDescriptor<UIListLayout, Vector2> prop_ACS("AbsoluteContentSize", category_Data, &UIListLayout::getAbsoluteContentSize, &UIListLayout::setAbsoluteContentSize);
	static Reflection::PropDescriptor<UIListLayout, float> prop_PadOff("PaddingOffset", category_Data, &UIListLayout::getPaddingOffset, &UIListLayout::setPaddingOffset);

	UIListLayout::UIListLayout()
		: DescribedCreatable<UIListLayout, Instance, sUIListLayout>("UIListLayout")
		, absoluteContentSize(Vector2(0, 0))
		, paddingOffset(0.0f)
	{
	}

	void UIListLayout::setAbsoluteContentSize(Vector2 value)
	{
		if (absoluteContentSize != value)
		{
			absoluteContentSize = value;
			raisePropertyChanged(prop_ACS);
		}
	}

	void UIListLayout::setPaddingOffset(float value)
	{
		if (paddingOffset != value)
		{
			paddingOffset = value;
			raisePropertyChanged(prop_PadOff);
		}
	}

	UICorner::UICorner() : DescribedCreatable<UICorner, Instance, sUICorner>("UICorner") {}
	UIPadding::UIPadding() : DescribedCreatable<UIPadding, Instance, sUIPadding>("UIPadding") {}

	const char* const sUIGridLayout = "UIGridLayout";
	const char* const sUIScale = "UIScale";
	const char* const sUIStroke = "UIStroke";
	const char* const sUIGradient = "UIGradient";
	const char* const sUIAspectRatioConstraint = "UIAspectRatioConstraint";
	const char* const sUISizeConstraint = "UISizeConstraint";
	const char* const sUITextSizeConstraint = "UITextSizeConstraint";
	const char* const sCanvasGroup = "CanvasGroup";
	const char* const sViewportFrame = "ViewportFrame";

#define RZ_SETTER(Cls, Fn, Type, Member, Prop) \
	void Cls::Fn(Type value) { if (Member != value) { Member = value; raisePropertyChanged(Prop); } }

	static Reflection::PropDescriptor<UIGridLayout, Vector2> prop_GACS("AbsoluteContentSize", category_Data, &UIGridLayout::getAbsoluteContentSize, &UIGridLayout::setAbsoluteContentSize);
	static Reflection::PropDescriptor<UIGridLayout, UDim2> prop_GCS("CellSize", category_Data, &UIGridLayout::getCellSize, &UIGridLayout::setCellSize);
	static Reflection::PropDescriptor<UIGridLayout, UDim2> prop_GCP("CellPadding", category_Data, &UIGridLayout::getCellPadding, &UIGridLayout::setCellPadding);
	static Reflection::PropDescriptor<UIScale, float> prop_Scale("Scale", category_Data, &UIScale::getScale, &UIScale::setScale);
	static Reflection::PropDescriptor<UIStroke, float> prop_Thick("Thickness", category_Data, &UIStroke::getThickness, &UIStroke::setThickness);
	static Reflection::PropDescriptor<UIStroke, float> prop_STr("Transparency", category_Data, &UIStroke::getTransparency, &UIStroke::setTransparency);
	static Reflection::PropDescriptor<UIStroke, Color3> prop_SCol("Color", category_Data, &UIStroke::getColor, &UIStroke::setColor);
	static Reflection::PropDescriptor<UIGradient, float> prop_GRot("Rotation", category_Data, &UIGradient::getRotation, &UIGradient::setRotation);
	static Reflection::PropDescriptor<UIAspectRatioConstraint, float> prop_AR("AspectRatio", category_Data, &UIAspectRatioConstraint::getAspectRatio, &UIAspectRatioConstraint::setAspectRatio);
	static Reflection::PropDescriptor<UISizeConstraint, Vector2> prop_MinS("MinSize", category_Data, &UISizeConstraint::getMinSize, &UISizeConstraint::setMinSize);
	static Reflection::PropDescriptor<UISizeConstraint, Vector2> prop_MaxS("MaxSize", category_Data, &UISizeConstraint::getMaxSize, &UISizeConstraint::setMaxSize);
	static Reflection::PropDescriptor<UITextSizeConstraint, int> prop_MinT("MinTextSize", category_Data, &UITextSizeConstraint::getMinTextSize, &UITextSizeConstraint::setMinTextSize);
	static Reflection::PropDescriptor<UITextSizeConstraint, int> prop_MaxT("MaxTextSize", category_Data, &UITextSizeConstraint::getMaxTextSize, &UITextSizeConstraint::setMaxTextSize);
	static Reflection::PropDescriptor<CanvasGroup, float> prop_GT("GroupTransparency", category_Data, &CanvasGroup::getGroupTransparency, &CanvasGroup::setGroupTransparency);

	UIGridLayout::UIGridLayout() : DescribedCreatable<UIGridLayout, Instance, sUIGridLayout>("UIGridLayout"), absoluteContentSize(Vector2(0, 0)), cellSize(UDim2(0, 100, 0, 100)), cellPadding(UDim2(0, 5, 0, 5)) {}
	RZ_SETTER(UIGridLayout, setAbsoluteContentSize, Vector2, absoluteContentSize, prop_GACS)
	RZ_SETTER(UIGridLayout, setCellSize, UDim2, cellSize, prop_GCS)
	RZ_SETTER(UIGridLayout, setCellPadding, UDim2, cellPadding, prop_GCP)

	UIScale::UIScale() : DescribedCreatable<UIScale, Instance, sUIScale>("UIScale"), scale(1.0f) {}
	RZ_SETTER(UIScale, setScale, float, scale, prop_Scale)

	UIStroke::UIStroke() : DescribedCreatable<UIStroke, Instance, sUIStroke>("UIStroke"), thickness(1.0f), transparency(0.0f), color(Color3(0, 0, 0)) {}
	RZ_SETTER(UIStroke, setThickness, float, thickness, prop_Thick)
	RZ_SETTER(UIStroke, setTransparency, float, transparency, prop_STr)
	RZ_SETTER(UIStroke, setColor, Color3, color, prop_SCol)

	UIGradient::UIGradient() : DescribedCreatable<UIGradient, Instance, sUIGradient>("UIGradient"), rotation(0.0f) {}
	RZ_SETTER(UIGradient, setRotation, float, rotation, prop_GRot)

	UIAspectRatioConstraint::UIAspectRatioConstraint() : DescribedCreatable<UIAspectRatioConstraint, Instance, sUIAspectRatioConstraint>("UIAspectRatioConstraint"), aspectRatio(1.0f) {}
	RZ_SETTER(UIAspectRatioConstraint, setAspectRatio, float, aspectRatio, prop_AR)

	UISizeConstraint::UISizeConstraint() : DescribedCreatable<UISizeConstraint, Instance, sUISizeConstraint>("UISizeConstraint"), minSize(Vector2(0, 0)), maxSize(Vector2(1e9f, 1e9f)) {}
	RZ_SETTER(UISizeConstraint, setMinSize, Vector2, minSize, prop_MinS)
	RZ_SETTER(UISizeConstraint, setMaxSize, Vector2, maxSize, prop_MaxS)

	UITextSizeConstraint::UITextSizeConstraint() : DescribedCreatable<UITextSizeConstraint, Instance, sUITextSizeConstraint>("UITextSizeConstraint"), minTextSize(1), maxTextSize(100) {}
	RZ_SETTER(UITextSizeConstraint, setMinTextSize, int, minTextSize, prop_MinT)
	RZ_SETTER(UITextSizeConstraint, setMaxTextSize, int, maxTextSize, prop_MaxT)

	CanvasGroup::CanvasGroup() : DescribedCreatable<CanvasGroup, Frame, sCanvasGroup>(), groupTransparency(0.0f) { setName("CanvasGroup"); }
	RZ_SETTER(CanvasGroup, setGroupTransparency, float, groupTransparency, prop_GT)

	ViewportFrame::ViewportFrame() : DescribedCreatable<ViewportFrame, Frame, sViewportFrame>() { setName("ViewportFrame"); }
}
