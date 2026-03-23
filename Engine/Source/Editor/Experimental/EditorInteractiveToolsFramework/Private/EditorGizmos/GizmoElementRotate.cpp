// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorGizmos/GizmoElementRotate.h"

FGizmoElementRotateAxisStyle::FGizmoElementRotateAxisStyle()
{
	PixelHitDistanceThreshold = 10.0f;
}

FGizmoElementRotateArcballStyle::FGizmoElementRotateArcballStyle()
{
	Colors.Default = FLinearColor(0.9f, 0.9f, 0.9f, 0.1f);
	LineColors.Default = (Colors.Default.GetValue() * 0.25f).CopyWithNewOpacity(1.0f);
	PixelHitDistanceThreshold = 15.0f;
}
