// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"

class FRDGBuilder;
class FScene;
class FViewInfo;
struct FSceneTextures;

void RenderMaterialCacheGlobalFieldVisualization(
	FRDGBuilder& GraphBuilder,
	FScene& Scene,
	const FSceneTextures& SceneTextures,
	TArrayView<const FViewInfo> Views
);
