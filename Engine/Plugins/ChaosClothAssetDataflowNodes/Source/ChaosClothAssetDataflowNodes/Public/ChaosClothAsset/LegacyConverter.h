// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#define UE_API CHAOSCLOTHASSETDATAFLOWNODES_API

class UChaosClothAsset;
class UClothingAssetCommon;

namespace UE::Chaos::ClothAsset
{
	/** Result of a legacy-to-ChaosClothAsset conversion. */
	struct FChaosClothAssetLegacyConverterResult
	{
		/** Newly created cloth asset; nullptr on failure. */
		UChaosClothAsset* CreatedAsset = nullptr;
		/** Object path of the created asset, or empty on failure. */
		FString CreatedAssetPath;
		/** Populated on failure with the user-visible error. */
		FText ErrorText;
	};

	/**
	 * Converts a legacy UClothingAssetCommon (the cloth asset driven by UChaosClothingSimulationFactory)
	 * into a new UChaosClothAsset built from the DF_LegacyClothingAssetTemplate Dataflow template.
	 *
	 * The new asset's Dataflow graph is baked from the legacy values so it is directly editable as if
	 * authored from scratch: the geometry import node holds a live reference to the source legacy asset
	 * (for Reimport), one WeightMapNode is appended per legacy weight map (values rescaled to [0,1]
	 * with the consuming Simulation node's Low/High adjusted by LegacyMax), a "LegacyTetherFixedEnds"
	 * SelectionNode is appended for tether anchors, and scalar UChaosClothConfig / UChaosClothSharedSimConfig
	 * values are written onto the existing Simulation* config nodes via UProperty reflection.
	 */
	UE_EXPERIMENTAL(5.8, "This converter is experimental. Use at your own risk!")
	class FChaosClothAssetLegacyConverter
	{
	public:
		/**
		 * Create a new UChaosClothAsset at OutputPackagePath/AssetName from the legacy template and
		 * bake the legacy values onto it.
		 */
		static UE_API FChaosClothAssetLegacyConverterResult Convert(
			const UClothingAssetCommon* SourceAsset,
			const FString& OutputPackagePath,
			const FString& AssetName);

		/**
		 * Convert into an existing UChaosClothAsset (mutating it in place). The target's embedded
		 * Dataflow is reset to a duplicate of the legacy conversion template, then all legacy values
		 * are baked onto the graph + variable overrides as in Convert(). Used by the Export Clothing
		 * Asset right-click menu, which pre-creates the destination asset before invoking the
		 * exporter.
		 */
		static UE_API FChaosClothAssetLegacyConverterResult ConvertInto(
			const UClothingAssetCommon* SourceAsset,
			UChaosClothAsset* TargetAsset);
	};
}

#undef UE_API
