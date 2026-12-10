// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Hash/Blake3.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPtr.h"
#include "CharacterTextureSynthesisModelSettings.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UTextureSynthesisConfig;

/**
 * The texture synthesis model an appearance uses and its options. Where the model's outputs go, and which property holds
 * its inputs, is configured by the texture synthesis mapping (UCharacterMaterialEditTextureSynthesisMappings).
 */
USTRUCT()
struct FCharacterTextureSynthesisModelSettings
{
	GENERATED_BODY()

	/** The model, a TS config asset; its class is the model kind, which defines the inputs, options and outputs. */
	UPROPERTY(EditAnywhere, Category = "Texture Synthesis")
	TSoftObjectPtr<UTextureSynthesisConfig> Model;

	/** The options of Model, a value of its options struct (UTextureSynthesisConfig::GetOptionsStruct). */
	UPROPERTY(EditAnywhere, Category = "Texture Synthesis", meta = (StructTypeConst))
	FInstancedStruct Options;

	/** Model when it is loaded already; null otherwise. Never loads. */
	UE_API const UTextureSynthesisConfig* FindModel() const;

	/** FindModel, or null with the reason: Model is not set, or not loaded. */
	UE_API const UTextureSynthesisConfig* FindModel(FString& OutError) const;

	/**
	 * Model, loaded synchronously when it is not yet; null when it is not set or does not load. For validation and the
	 * details panel; the texture synthesis tool never waits for a load (LoadModelAsync).
	 */
	UE_API const UTextureSynthesisConfig* LoadModel() const;

	/**
	 * Calls InOnLoaded on the game thread with Model once it is loaded: at once when it is loaded already, not set, or failed
	 * to load before (HasModelLoadFailed), else after an asynchronous load.
	 */
	UE_API void LoadModelAsync(TFunction<void(const UTextureSynthesisConfig*)> InOnLoaded) const;

	/**
	 * The model version a texture synthesis session reports once it loaded Model with Options
	 * (UTextureSynthesisConfig::GetInstalledModelVersion), for a host without a session such as the assembly. Loads Model
	 * synchronously when it is not loaded yet. Empty, with the reason, when it cannot be read. Game thread.
	 */
	UE_API FString GetInstalledModelVersion(FString& OutError) const;

	/** Whether Model failed to load before; a failed path is not retried for the rest of the process. */
	UE_API bool HasModelLoadFailed() const;

	/** Whether Model is set, not loaded, and not known to fail: what LoadModelAsync would load. */
	UE_API bool IsModelLoadPending() const;

	/**
	 * Identifies what changes the synthesized pixels: the model (its path and version) and its options. Loads nothing: the
	 * version is the loaded model's (FindModel), empty while it is not loaded.
	 */
	UE_API FBlake3Hash HashSynthesisInputs() const;

	/** Gives Options InModel's options struct, keeping its value when it has that type already. Returns whether it changed. */
	UE_API bool SyncOptions(const UTextureSynthesisConfig* InModel);

	/** Checks that Model is set and loads, and that Options is of its options struct. One message per problem. */
	UE_API void Validate(FName InAppearanceName, TArray<FText>& OutErrors) const;

	bool operator==(const FCharacterTextureSynthesisModelSettings& InOther) const = default;
};

#undef UE_API
