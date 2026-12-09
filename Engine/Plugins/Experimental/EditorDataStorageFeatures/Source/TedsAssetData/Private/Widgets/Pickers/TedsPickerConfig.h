// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetThumbnail.h"
#include "Containers/Map.h"
#include "EditorConfigBase.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "TedsPickerConfig.generated.h"

/** Persisted row tooltip expansion choice for a picker instance. */
UENUM()
enum class ETedsPickerToolTipExpansion : uint8
{
	/** The toggle was never used for this picker; the construction-time default applies. */
	Unset,
	/** Row tooltips open collapsed to their summary. */
	Collapsed,
	/** Row tooltips open fully expanded. */
	Expanded,
};

/** Persisted view preferences for a picker instance. */
USTRUCT()
struct FTedsPickerViewConfig
{
	GENERATED_BODY()

	/** The current thumbnail size, stored as uint8 because EThumbnailSize is not a UENUM. */
	UPROPERTY()
	uint8 ThumbnailSize = static_cast<uint8>(EThumbnailSize::Medium);

	/** The persisted size as a valid enum; a hand-edited or stale config value falls back to Medium. */
	EThumbnailSize GetThumbnailSize() const;

	/** Whether row tooltips open expanded; Unset keeps the picker's construction-time default. */
	UPROPERTY()
	ETedsPickerToolTipExpansion ExpandToolTips = ETedsPickerToolTipExpansion::Unset;

	/** The persisted expansion state, or bDefaultValue when it was never set for this picker. */
	bool GetExpandToolTips(bool bDefaultValue) const;
};

/** Persisted per-instance picker options. */
USTRUCT()
struct FTedsPickerInstanceConfig
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsPickerViewConfig View;
};

/**
 * EditorConfig store for picker options, keyed by a caller-supplied picker id.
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

	/** Persists the new tooltip expansion state for the given picker id. */
	void SetExpandToolTips(FName PickerId, bool bExpandToolTips);

	UPROPERTY(meta=(EditorConfig))
	TMap<FName, FTedsPickerInstanceConfig> Instances;

private:
	static TObjectPtr<UTedsPickerConfig> Instance;
};
