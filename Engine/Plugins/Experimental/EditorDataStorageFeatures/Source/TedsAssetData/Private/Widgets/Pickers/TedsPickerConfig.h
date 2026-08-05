// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetThumbnail.h"
#include "Containers/Map.h"
#include "EditorConfigBase.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "TedsPickerConfig.generated.h"

/** View state shared by the TEDS pickers, embedded in each picker's per-instance config. */
USTRUCT()
struct FTedsPickerViewConfig
{
	GENERATED_BODY()

	/** The current thumbnail size, stored as uint8 because EThumbnailSize is not a UENUM. */
	UPROPERTY()
	uint8 ThumbnailSize = static_cast<uint8>(EThumbnailSize::Medium);

	/** The persisted size as a valid enum; a hand-edited or stale config value falls back to Medium. */
	EThumbnailSize GetThumbnailSize() const;
};

/** Persisted per-instance view options for STedsAssetPickerView. */
USTRUCT()
struct FTedsPickerInstanceConfig
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsPickerViewConfig View;
};

/**
 * EditorConfig store for STedsAssetPickerView options, keyed by a caller-supplied picker id,
 * so each picker instance remembers its own options regardless of which context hosts it.
 * Pickers that don't supply an id share a single default slot and overwrite each other's options.
 */
UCLASS(EditorConfig="TedsPicker")
class UTedsPickerConfig : public UEditorConfigBase
{
	GENERATED_BODY()

public:
	static void Initialize();

	/** Releases the root reference taken by Initialize; called on module shutdown so the instance doesn't outlive the module. */
	static void Shutdown();

	static UTedsPickerConfig* Get();

	FTedsPickerInstanceConfig& GetInstanceConfig(FName PickerId);

	UPROPERTY(meta=(EditorConfig))
	TMap<FName, FTedsPickerInstanceConfig> Instances;

private:
	static TObjectPtr<UTedsPickerConfig> Instance;
};
