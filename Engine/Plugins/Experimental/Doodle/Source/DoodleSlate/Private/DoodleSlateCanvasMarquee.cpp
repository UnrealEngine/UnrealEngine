// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasMarquee.h"
#include "Layout/PaintGeometry.h"
#include "Math/Box2D.h"
#include "Rendering/DrawElementTypes.h"
#include "Rendering/SlateLayoutTransform.h"
#include "Styling/AppStyle.h"

namespace UE::Doodle
{

void FSlateCanvasMarquee::Start(FVector2f InPoint)
{
	StartPoint = InPoint;
	EndPoint = StartPoint;
	bActive = true;
}

void FSlateCanvasMarquee::Update(FVector2f InPoint)
{
	EndPoint = InPoint;
}

void FSlateCanvasMarquee::Paint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, uint32 InLayerId) const
{
	if (bActive)
	{
		const FBox2f Box = MakeBox();
		const FPaintGeometry Geometry = InAllottedGeometry.ToPaintGeometry(Box.GetSize(), FSlateLayoutTransform(1.f, Box.GetCenter() - 0.5f * Box.GetSize()));
		FSlateDrawElement::MakeBox(OutDrawElements, InLayerId, Geometry, FAppStyle::GetBrush(TEXT("MarqueeSelection")));
	}
}

FBox2f FSlateCanvasMarquee::MakeBox() const
{
	if (bActive)
	{
		FBox2f Box(ForceInit);
		Box += StartPoint;
		Box += EndPoint;
		return Box;
	}
	return FBox2f();
}

void FSlateCanvasMarquee::End()
{
	bActive = false;
}

} // UE::Doodle
