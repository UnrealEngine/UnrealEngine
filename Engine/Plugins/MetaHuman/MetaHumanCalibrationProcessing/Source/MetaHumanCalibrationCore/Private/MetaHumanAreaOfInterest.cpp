// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaHumanAreaOfInterest.h"

FSlateRect FMetaHumanAreaOfInterest::GetSlateRect() const
{
	return FSlateRect(FVector2f(TopLeft), FVector2f(BottomRight));
}

void FMetaHumanAreaOfInterest::SetFromSlateRect(const FSlateRect& InSlateRect)
{
	TopLeft = FVector2D(InSlateRect.GetTopLeft());
	BottomRight = FVector2D(InSlateRect.GetBottomRight());
}

FBox2D FMetaHumanAreaOfInterest::GetBox2D() const
{
	return FBox2D(TopLeft, BottomRight);
}

void FMetaHumanAreaOfInterest::SetFromBox2D(const FBox2D& InBox)
{
	TopLeft = InBox.Min;
	BottomRight = InBox.Max;
}