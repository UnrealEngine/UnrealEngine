// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "KismetNodes/SGraphNodeK2Base.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

#define UE_API KISMET_API

class FText;
class SWidget;
class UK2Node;
struct FMargin;
struct FSlateBrush;

class SGraphNodeK2Var : public SGraphNodeK2Base
{
public:
	SLATE_BEGIN_ARGS(SGraphNodeK2Var){}
	SLATE_END_ARGS()

	UE_API void Construct( const FArguments& InArgs, UK2Node* InNode );

	UE_API virtual const FSlateBrush* GetShadowBrush(bool bSelected) const override;

	UE_API virtual void GetDiffHighlightBrushes(const FSlateBrush*& BackgroundOut, const FSlateBrush*& ForegroundOut) const override;

	// SGraphNode interface
	UE_API virtual void UpdateGraphNode() override;
	// End of SGraphNode interface

protected:
	// SGraphNode interface: literal nodes accept a single actor dragged from the scene outliner as their new object reference
	UE_API virtual void OnActorsDraggedOver(const TSharedPtr<FActorDragDropGraphEdOp>& DragDropOp) override;
	UE_API virtual void OnActorsDropped(FActorDragDropGraphEdOp& DragDropOp) override;
	// End of SGraphNode interface

	UE_API FSlateColor GetVariableColor() const;

	// Allow derived classes to override title widget
	UE_API virtual TSharedRef<SWidget> UpdateTitleWidget(FText InTitleText, TSharedPtr<SWidget> InTitleWidget, EHorizontalAlignment& InOutTitleHAlign, FMargin& InOutTitleMargin) const;
};

#undef UE_API
