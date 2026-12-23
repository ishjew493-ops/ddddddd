#pragma once

#include "V8Tree/Instance.h"
#include "V8DataModel/Frame.h"

namespace RBX
{
	extern const char* const sUIListLayout;
	extern const char* const sUICorner;
	extern const char* const sUIPadding;

	// stub UI layout classes (the 2016 engine has none). Layout itself is driven from Lua.
	class UIListLayout
		: public DescribedCreatable<UIListLayout, Instance, sUIListLayout>
	{
	public:
		UIListLayout();
		Vector2 getAbsoluteContentSize() const { return absoluteContentSize; }
		void setAbsoluteContentSize(Vector2 value);
		float getPaddingOffset() const { return paddingOffset; }
		void setPaddingOffset(float value);
	private:
		Vector2 absoluteContentSize;
		float paddingOffset;
	};

	class UICorner
		: public DescribedCreatable<UICorner, Instance, sUICorner>
	{
	public:
		UICorner();
	};

	class UIPadding
		: public DescribedCreatable<UIPadding, Instance, sUIPadding>
	{
	public:
		UIPadding();
	};

	extern const char* const sUIGridLayout;
	extern const char* const sUIScale;
	extern const char* const sUIStroke;
	extern const char* const sUIGradient;
	extern const char* const sUIAspectRatioConstraint;
	extern const char* const sUISizeConstraint;
	extern const char* const sUITextSizeConstraint;
	extern const char* const sCanvasGroup;
	extern const char* const sViewportFrame;

	class UIGridLayout : public DescribedCreatable<UIGridLayout, Instance, sUIGridLayout>
	{
	public:
		UIGridLayout();
		Vector2 getAbsoluteContentSize() const { return absoluteContentSize; }
		void setAbsoluteContentSize(Vector2 value);
		UDim2 getCellSize() const { return cellSize; }
		void setCellSize(UDim2 value);
		UDim2 getCellPadding() const { return cellPadding; }
		void setCellPadding(UDim2 value);
	private:
		Vector2 absoluteContentSize;
		UDim2 cellSize;
		UDim2 cellPadding;
	};

	class UIScale : public DescribedCreatable<UIScale, Instance, sUIScale>
	{
	public:
		UIScale();
		float getScale() const { return scale; }
		void setScale(float value);
	private:
		float scale;
	};

	class UIStroke : public DescribedCreatable<UIStroke, Instance, sUIStroke>
	{
	public:
		UIStroke();
		float getThickness() const { return thickness; }
		void setThickness(float v);
		float getTransparency() const { return transparency; }
		void setTransparency(float v);
		Color3 getColor() const { return color; }
		void setColor(Color3 v);
	private:
		float thickness;
		float transparency;
		Color3 color;
	};

	class UIGradient : public DescribedCreatable<UIGradient, Instance, sUIGradient>
	{
	public:
		UIGradient();
		float getRotation() const { return rotation; }
		void setRotation(float v);
	private:
		float rotation;
	};

	class UIAspectRatioConstraint : public DescribedCreatable<UIAspectRatioConstraint, Instance, sUIAspectRatioConstraint>
	{
	public:
		UIAspectRatioConstraint();
		float getAspectRatio() const { return aspectRatio; }
		void setAspectRatio(float v);
	private:
		float aspectRatio;
	};

	class UISizeConstraint : public DescribedCreatable<UISizeConstraint, Instance, sUISizeConstraint>
	{
	public:
		UISizeConstraint();
		Vector2 getMinSize() const { return minSize; }
		void setMinSize(Vector2 v);
		Vector2 getMaxSize() const { return maxSize; }
		void setMaxSize(Vector2 v);
	private:
		Vector2 minSize, maxSize;
	};

	class UITextSizeConstraint : public DescribedCreatable<UITextSizeConstraint, Instance, sUITextSizeConstraint>
	{
	public:
		UITextSizeConstraint();
		int getMinTextSize() const { return minTextSize; }
		void setMinTextSize(int v);
		int getMaxTextSize() const { return maxTextSize; }
		void setMaxTextSize(int v);
	private:
		int minTextSize, maxTextSize;
	};

	// Frame lookalikes (render as plain frames)
	class CanvasGroup : public DescribedCreatable<CanvasGroup, Frame, sCanvasGroup>
	{
	public:
		CanvasGroup();
		float getGroupTransparency() const { return groupTransparency; }
		void setGroupTransparency(float v);
	private:
		float groupTransparency;
	};

	class ViewportFrame : public DescribedCreatable<ViewportFrame, Frame, sViewportFrame>
	{
	public:
		ViewportFrame();
	};
}
