// Copyright Epic Games, Inc. All Rights Reserved.

#include "KismetPins/SGraphPinVector.h"

TAutoConsoleVariable<bool> CVarGraphEditorLUFViewVector(
	TEXT("GraphEditor.LUFView.Vector"),
	false,
	TEXT("Enable LUF view mode for FVector graph pins when the global coordinate system is LUF."),
	ECVF_Default);

TAutoConsoleVariable<bool> CVarGraphEditorLUFViewRotator(
	TEXT("GraphEditor.LUFView.Rotator"),
	false,
	TEXT("Enable LUF view mode for FRotator graph pins when the global coordinate system is LUF."),
	ECVF_Default);

const FName GraphEditorSpatialMetadataKey(TEXT("Spatial"));
