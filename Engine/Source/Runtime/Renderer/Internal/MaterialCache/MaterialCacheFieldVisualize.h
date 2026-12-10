// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
