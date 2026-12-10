// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Layout/Children.h"
#include "Layout/Margin.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SPanel.h"

#define UE_API TEDSNAVIGATIONCONTEXT_API

namespace UE::Editor::DataStorage::NavigationContext
{

enum class ERotatedBoxDirection : uint8
{
	/** Content reads top to bottom. */
	Clockwise,
	/** Content reads bottom to top, as with the titles of vertical tabs. */
	CounterClockwise,
};

/**
 * A box that turns its content a quarter turn so that it runs vertically.
 * Layout is rotated along with the content:
 *  - The box desires the content's size with width and height swapped
 *  - The content is given the box's height as its width.
 */
class SRotatedBox : public SPanel
{
public:
	SLATE_BEGIN_ARGS(SRotatedBox)
		: _Direction(ERotatedBoxDirection::CounterClockwise)
		, _Padding(0.0f)
	{}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_ARGUMENT(ERotatedBoxDirection, Direction)

		/** Space around the content, in the content's own unrotated frame. */
		SLATE_ARGUMENT(FMargin, Padding)
	SLATE_END_ARGS()

	UE_API SRotatedBox();
	UE_API virtual ~SRotatedBox() override;

	UE_API void Construct(const FArguments& InArgs);

	UE_API void SetContent(const TSharedRef<SWidget>& InContent);
	UE_API void SetDirection(ERotatedBoxDirection InDirection);
	UE_API void SetPadding(const FMargin& InPadding);

	// SWidget interface
	UE_API virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	UE_API virtual FChildren* GetChildren() override;
	UE_API virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	// End of SWidget interface

private:
	FSingleWidgetChildrenWithSlot ChildSlot;
	ERotatedBoxDirection Direction = ERotatedBoxDirection::CounterClockwise;
	FMargin Padding;
};

} // namespace UE::Editor::DataStorage::NavigationContext

#undef UE_API
