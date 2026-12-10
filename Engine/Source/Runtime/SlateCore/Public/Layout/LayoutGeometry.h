// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/SlateRect.h"
#include "Rendering/SlateLayoutTransform.h"
#include "Types/SlateVector2.h"

class FLayoutGeometry
{
public:
	FLayoutGeometry()
		: LocalSize(1.0f, 1.0f)
	{
	}

	explicit FLayoutGeometry(const FSlateLayoutTransform& InLocalToParent, const FVector2f& SizeInLocalSpace)
		: LocalToParent(InLocalToParent)
		, LocalSize(FVector2f(SizeInLocalSpace))
	{
	}

	const FSlateLayoutTransform& GetLocalToParentTransform() const 
	{ 
		return LocalToParent; 
	}

	FVector2f GetSizeInLocalSpace() const
	{
		return FVector2f(LocalSize);
	}

	FVector2f GetSizeInParentSpace() const
	{
		return FVector2f(TransformVector(LocalToParent, LocalSize));
	}

	FVector2f GetOffsetInParentSpace() const
	{
		return FVector2f(LocalToParent.GetTranslation());
	}

	FSlateRect GetRectInLocalSpace() const
	{
		return FSlateRect(FVector2f(0.0f, 0.0f), LocalSize);
	}

	FSlateRect GetRectInParentSpace() const
	{
		return TransformRect(LocalToParent, GetRectInLocalSpace());
	}

private:
	FSlateLayoutTransform LocalToParent;
	FVector2f LocalSize;
};

