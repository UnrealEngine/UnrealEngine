// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FRDGBuilder;
class FViewInfo;
struct FSceneTextures;

void RenderMaterialCacheFieldVisualization(
	FRDGBuilder& GraphBuilder,
	const FSceneTextures& SceneTextures,
	TArrayView<const FViewInfo> Views
);
