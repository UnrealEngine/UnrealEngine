// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "CascadeConvOptions.generated.h"

/** How to handle materials that lack the Niagara usage flags the converted renderers need. */
UENUM()
enum class ECascadeConvMaterialUsagePolicy : uint8
{
	/**
	 * Reuse materials that already support the required Niagara renderers. If usage flags are missing, create a compatible material instance beside the converted system and enable the required flags on it.
	 * For an existing constant material instance, copy its overrides and retain its parent. Unsupported material types or restricted instance permutations report a conversion error. Renderers within one converted system that use the same source material share one copy. Save the new material instances along with the converted system; the converter leaves the original materials and source meshes unchanged.
	 */
	CreateCopies UMETA(DisplayName = "Create Copies"),
	/**
	 * Keep the existing material assignments and enable missing Niagara usage flags directly on the referenced materials or material instances. Updating an instance leaves its parent unchanged.
	 * This modifies shared assets used by other effects and may compile additional shaders. Save the changed materials along with the converted system. Converting with this on several machines at once makes each one edit the same locked materials, so set their usage first with one batch -MaterialsOnly pass.
	 */
	UpdateExisting UMETA(DisplayName = "Update Existing"),
	/**
	 * Keep the existing material assignments without creating copies or requesting usage-flag changes. Missing Niagara usage flags are reported as conversion errors, and affected renderers may display the default material.
	 * Use this option to review and fix material compatibility yourself. The batch converter reports failure and does not save an unsuccessful conversion. Any automatic material-usage updates configured in the editor still apply.
	 */
	Preserve UMETA(DisplayName = "Preserve"),
};

/** How parameter distributions handle Blueprints that pass Scalar Rand or Vector Rand instance parameters. */
UENUM()
enum class ECascadeConvRandomParameterMode : uint8
{
	/** Cascade parameter distributions become a single User.<Name> parameter. A Blueprint that passes Scalar Rand or Vector Rand gets the upper bound only, and the conversion warns. */
	IgnoreAndWarn UMETA(DisplayName = "Ignore"),
	/** Also add User.<Name>_Low, defaulting to 1000000000 to mean unset. Blueprints migrated with Scalar Rand or Vector Rand set it, and each particle picks between <Name>_Low and <Name> like Cascade; plain values leave it unset and use <Name>. No migration changes are needed. */
	LowWithMarkerValue UMETA(DisplayName = "Unset Marker"),
	/** Also add User.<Name>_Low (defaulting to the Cascade value) and a User.<Name>_UseRange bool. When _UseRange is true each particle picks between <Name>_Low and <Name> like Cascade. Whatever drives the system must set _UseRange for Rand parameters. */
	LowWithBoolGate UMETA(DisplayName = "UseRange Gate"),
};

/** How the converted system responds to its owner's scale. */
UENUM()
enum class ECascadeConvOwnerScaleMode : uint8
{
	/** Match Cascade: positions, shape offsets and velocities ignore the owner scale, while drawn sprite sizes, world-space mesh scales, ribbon widths and light radii are multiplied by it. Adds per-particle attributes the renderers bind to. */
	EmulateCascade UMETA(DisplayName = "Emulate Cascade"),
	/** Use Niagara's own owner scale handling, which scales shape offsets and local-space positions but leaves sprite sizes, world-space mesh scales, ribbon widths and light radii unscaled. Suits systems never placed on a scaled owner. */
	Ignore UMETA(DisplayName = "Ignore"),
};

/** User-facing options for a Cascade->Niagara conversion, chosen in the convert dialog (or defaulted for headless). */
USTRUCT()
struct FCascadeConvOptions
{
	GENERATED_BODY()

	/** Convert eligible emitters to Lightweight (stateless) emitters. Emitters that map cleanly to the stateless pipeline are emitted as Lightweight emitters; emitters that use unsupported features (events, skeletal sampling, vector fields, etc.) fall back to the stateful stack. */
	UPROPERTY(EditAnywhere, Category = "Emitters", meta = (DisplayName = "Lightweight Emitters"))
	bool bConvertToLightweightEmitters = false;

	/** Stateless emitters always simulate in local space. By default a world-space Cascade emitter falls back to the stateful stack; enable this to convert it to Lightweight anyway (position-affecting motion may differ). */
	UPROPERTY(EditAnywhere, Category = "Emitters", meta = (DisplayName = "Include World-Space Emitters", EditCondition = "bConvertToLightweightEmitters"))
	bool bConvertWorldSpaceToLightweight = false;

	/** How the converted system responds to its owner's scale. Hover each choice for details. */
	UPROPERTY(EditAnywhere, Category = "Emitters", meta = (DisplayName = "Owner Scale", SegmentedDisplay))
	ECascadeConvOwnerScaleMode OwnerScaleMode = ECascadeConvOwnerScaleMode::EmulateCascade;

	/** How to handle materials that lack the Niagara usage flags the converted renderers need. Hover each choice for details. */
	UPROPERTY(EditAnywhere, Category = "Materials", meta = (DisplayName = "Material Usage", SegmentedDisplay))
	ECascadeConvMaterialUsagePolicy MaterialUsagePolicy = ECascadeConvMaterialUsagePolicy::UpdateExisting;

	/** How Cascade parameter distributions handle Blueprints that pass Scalar Rand or Vector Rand instance parameters. Hover each choice for details. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DisplayName = "Random Parameters", SegmentedDisplay))
	ECascadeConvRandomParameterMode RandomParameterMode = ECascadeConvRandomParameterMode::LowWithMarkerValue;

	/** After the batch finishes, show created or updated materials and their enabled usage flags, alongside conversion warnings and errors, sorted by asset, emitter, then message. */
	UPROPERTY(EditAnywhere, Category = "Output", meta = (DisplayName = "Show Summary Window"))
	bool bShowWarningsWindow = false;
};
