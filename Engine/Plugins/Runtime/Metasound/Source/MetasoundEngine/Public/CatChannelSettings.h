// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include "CatChannelSettings.generated.h"

class UCatChannelSchemaSet;

#define UE_API METASOUNDENGINE_API

/**
 * Project settings pointing at the cooked UCatChannelSchemaSet that supplies the concrete CAT formats
 * at runtime. The Engine-aware module loads it at startup and installs it as the CAT schema provider,
 * replacing the loose-JSON path. Mirrors the UMetaSoundSettings developer-settings pattern.
 */
UCLASS(MinimalAPI, config = MetaSound, defaultconfig, meta = (DisplayName = "CAT Channels"))
class UCatChannelSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UE_API UCatChannelSettings();

	/**
	 * The cooked schema-set asset with the concrete CAT formats. Defaults (in the ctor) to the one
	 * shipped in the plugin content; overridable via config. A DirectoriesToAlwaysCook rule
	 * (DefaultGame.ini) cooks it on every platform despite the soft reference.
	 */
	UPROPERTY(EditAnywhere, config, Category = "CAT", meta = (AllowedClasses = "/Script/MetasoundEngine.CatChannelSchemaSet"))
	TSoftObjectPtr<UCatChannelSchemaSet> SchemaSet;

	UE_API virtual FName GetCategoryName() const override;
};

#undef UE_API
