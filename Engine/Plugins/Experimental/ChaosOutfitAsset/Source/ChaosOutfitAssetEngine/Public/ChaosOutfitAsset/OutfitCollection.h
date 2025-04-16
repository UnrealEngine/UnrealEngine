// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

namespace UE::Chaos::OutfitAsset
{
	/**
	 * Outfit collection reserved group and attribute names.
	 */
	namespace OutfitCollection
	{
		namespace Group
		{
			CHAOSOUTFITASSETENGINE_API extern const FName Outfits;
			CHAOSOUTFITASSETENGINE_API extern const FName Pieces;
			CHAOSOUTFITASSETENGINE_API extern const FName BodySizes;
			CHAOSOUTFITASSETENGINE_API extern const FName BodyParts;
			CHAOSOUTFITASSETENGINE_API extern const FName Measurements;
		}
		namespace Attribute
		{
			namespace Outfits
			{
				CHAOSOUTFITASSETENGINE_API extern const FName Guid;  // FGuid
				CHAOSOUTFITASSETENGINE_API extern const FName BodySize;  // int32 -> BodySizes
				CHAOSOUTFITASSETENGINE_API extern const FName Name;  // FString
				CHAOSOUTFITASSETENGINE_API extern const FName PiecesStart;  // int32 -> Pieces
				CHAOSOUTFITASSETENGINE_API extern const FName PiecesCount;  // int32
			}
			namespace Pieces
			{
				CHAOSOUTFITASSETENGINE_API extern const FName Guid;  // FGuid
				CHAOSOUTFITASSETENGINE_API extern const FName Name;  // FString
			}
			namespace BodySizes
			{
				CHAOSOUTFITASSETENGINE_API extern const FName Name;  // FString
				CHAOSOUTFITASSETENGINE_API extern const FName BodyPartsStart;  // int32 -> BodyParts
				CHAOSOUTFITASSETENGINE_API extern const FName BodyPartsCount;  // int32
			}
			namespace BodyParts
			{
				CHAOSOUTFITASSETENGINE_API extern const FName SkeletalMesh;  // FString
			}
			namespace Measurements
			{
				CHAOSOUTFITASSETENGINE_API extern const FName Name;  // FString
			}
		}
	}  // namespace OutfitCollection

	/** Default body size name, when an outfit is created without any specific body size. */
	CHAOSOUTFITASSETENGINE_API extern const FName DefaultBodySize;
}  // namespace UE::Chaos::OutfitAsset
