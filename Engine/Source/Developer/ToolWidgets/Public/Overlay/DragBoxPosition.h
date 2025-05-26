// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Types/SlateEnums.h"
#include "DragBoxPosition.generated.h"

/** Used to restore position of widget in SDraggableBoxOverlay. */
USTRUCT()
struct FToolWidget_DragBoxPosition
{
	GENERATED_BODY()

	UPROPERTY()
	FVector2f RelativeOffset;

	UPROPERTY()
	TEnumAsByte<EHorizontalAlignment> HAlign;

	UPROPERTY()
	TEnumAsByte<EVerticalAlignment> VAlign;

	FToolWidget_DragBoxPosition() = default;
	explicit FToolWidget_DragBoxPosition(
		const FVector2f& RelativeOffset, const TEnumAsByte<EHorizontalAlignment>& HAlign, const TEnumAsByte<EVerticalAlignment>& VAlign
		)
		: RelativeOffset(RelativeOffset)
		, HAlign(HAlign)
		, VAlign(VAlign)
	{}
};
