// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/SoftObjectPtr.h"

#include "TextureSynthesisSettings.generated.h"

#define UE_API TEXTURESYNTHESIS_API

class UTextureSynthesisConfig;

/**
 * The settings of the texture synthesis: a plain object (not a project settings page) whose config properties come from
 * the plugin's Config/DefaultTextureSynthesis.ini (config name TextureSynthesis). A project or a host overrides them in its
 * own TextureSynthesis ini section. They name the TS config asset that the process reads its model from when no host passes
 * another one and no override (-TextureSynthesisModel= or TextureSynthesis.ModelSource) names a loose folder.
 */
UCLASS(MinimalAPI, config = TextureSynthesis)
class UTextureSynthesisSettings : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * The TS config asset of the process: the plugin's stylized model by default (the ini of the plugin), imported from the
	 * plugin's Resources folder. Read when a model loads; a model that is loaded keeps its asset. Naming an asset here
	 * does not cook it: a project that ships the texture synthesis cooks its asset with an AssetManager rule for the primary
	 * asset type TextureSynthesisConfig (CookRule=AlwaysCook) whose directories contain the asset.
	 */
	UPROPERTY(config, meta = (Untracked))
	TSoftObjectPtr<UTextureSynthesisConfig> DefaultConfig;
};

#undef UE_API
