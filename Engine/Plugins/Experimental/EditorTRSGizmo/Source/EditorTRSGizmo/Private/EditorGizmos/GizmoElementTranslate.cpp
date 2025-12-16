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
	Colors.Default = FLinearColor(0.418984f, 0.745564f, 0.835069f);
	PixelHitDistanceThreshold = 30.0f;
}
