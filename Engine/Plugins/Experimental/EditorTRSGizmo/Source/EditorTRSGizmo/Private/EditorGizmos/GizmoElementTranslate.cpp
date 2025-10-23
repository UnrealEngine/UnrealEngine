// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorGizmos/GizmoElementTranslate.h"

FGizmoElementTranslateAxisStyle::FGizmoElementTranslateAxisStyle()
{
	PixelHitDistanceThreshold = 15.0f;
}

FGizmoElementTranslatePlanarStyle::FGizmoElementTranslatePlanarStyle()
{
	PixelHitDistanceThreshold = 10.0f;
}

FGizmoElementTranslateUniformStyle::FGizmoElementTranslateUniformStyle()
{
	Colors.Default = FLinearColor(0.296875f, 0.296875f, 0.296875f);
	PixelHitDistanceThreshold = 30.0f;
}
