// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Layout/Margin.h"
#include "Math/MathFwd.h"
#include "Math/Vector2D.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ReflectedTypeAccessors.h"
#include "Widgets/Layout/Anchors.h"

#include "AnchorData.generated.h"

USTRUCT(BlueprintType)
struct FAnchorData
{
public:
	GENERATED_USTRUCT_BODY()

public:

	/** Offset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=AnchorData)
	FMargin Offsets;
	
	/** Anchors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=AnchorData)
	FAnchors Anchors;

	/**
	 * Alignment is the pivot point of the widget.  Starting in the upper left at (0,0),
	 * ending in the lower right at (1,1).  Moving the alignment point allows you to move
	 * the origin of the widget.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=AnchorData)
	FVector2D Alignment = FVector2D::ZeroVector;

	/**
	* Compares this set of FAnchorData with another for equality.
	*
	* @param Other The other FAnchorData.
	* @return true if the two FAnchors are equal, false otherwise.
	*/
	bool operator==(const FAnchorData& Other) const
	{
		return Offsets == Other.Offsets && 
			   Anchors == Other.Anchors && 
			   Alignment == Other.Alignment;
	}

	/**
	* Compares this set of FAnchorData with another for inequality.
	*
	* @param Other The other FAnchorData.
	* @return true if the two FAnchors are not equal, false otherwise.
	*/
	bool operator!=(const FAnchorData& Other) const
	{
		return !(*this == Other);
	}
};
