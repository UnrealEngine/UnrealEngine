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
 * Pickers that don't supply an id keep their options as transient widget state and never reach this store.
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

	/** The persisted options for the given picker id, creating a default entry on first access. Mutation goes through the setters below. */
	const FTedsPickerInstanceConfig& GetInstanceConfig(FName PickerId);

	/** Persists the new thumbnail size for the given picker id. */
	void SetThumbnailSize(FName PickerId, EThumbnailSize ThumbnailSize);

	UPROPERTY(meta=(EditorConfig))
	TMap<FName, FTedsPickerInstanceConfig> Instances;

private:
	static TObjectPtr<UTedsPickerConfig> Instance;
};
