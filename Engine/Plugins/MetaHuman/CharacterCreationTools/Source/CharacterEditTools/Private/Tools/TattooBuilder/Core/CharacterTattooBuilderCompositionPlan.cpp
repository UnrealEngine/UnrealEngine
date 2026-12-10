// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderCompositionPlan.h"

#include "Engine/Texture2D.h"
#include "Hash/CityHash.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampProjection.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::CharacterEditTools::Tattoo::CompositionPlan::Private
{
	uint64 HashCombine64(uint64 InA, uint64 InB)
	{
		return CityHash128to64(Uint128_64(InA, InB));
	}

	uint64 HashDouble(double InValue)
	{
		return CityHash64(reinterpret_cast<const char*>(&InValue), sizeof(InValue));
	}

	uint64 HashVector(const FVector2D& InValue)
	{
		return HashCombine64(HashDouble(InValue.X), HashDouble(InValue.Y));
	}

	/** skin_routing._pixels: everything that changes pixels (not the id, name, visibility or aspect lock; hidden layers are not planned). */
	uint64 PixelKey(const FCharacterTattooBuilderLayer& InLayer, const FString& InSnapshotRevision)
	{
		uint64 Key = HashCombine64(GetTypeHash(static_cast<uint8>(InLayer.Kind)), GetTypeHash(InLayer.Opacity));
		Key = HashCombine64(Key, GetTypeHash(InLayer.Artwork.Get()));
		if (InLayer.Artwork)
		{
			Key = HashCombine64(Key, GetTypeHash(InLayer.Artwork->GetPathName()));
			// Reimport can replace texture source data or its resource without changing the UObject or its path.
			Key = HashCombine64(Key, GetTypeHash(InLayer.Artwork->GetResource()));
#if WITH_EDITORONLY_DATA
			const FTextureSource& ArtworkSource = InLayer.Artwork->GetPartial<FTextureBuildData>().Source;
			if (ArtworkSource.IsValid())
			{
				Key = HashCombine64(Key, GetTypeHash(ArtworkSource.GetId()));
			}
#endif
		}
		if (InLayer.Kind == ECharacterTattooBuilderLayerKind::UV)
		{
			Key = HashCombine64(Key, GetTypeHash(InLayer.UV.Surface));
			Key = HashCombine64(Key, HashVector(InLayer.UV.Center));
			Key = HashCombine64(Key, HashVector(InLayer.UV.Size));
			Key = HashCombine64(Key, HashDouble(InLayer.UV.RotationDegrees));
		}
		else
		{
			// The projection identity covers the geometry and the snapshot (skin_routing: projection reference revision).
			Key = HashCombine64(Key, GetTypeHash(FCharacterTattooBuilderStampProjection::MakeKey(InLayer.Stamp, InSnapshotRevision)));
		}
		return Key;
	}
}

namespace UE::CharacterEditTools::Tattoo
{
	void BuildCompositionPlan(const FCharacterTattooBuilderState& InState, const FCharacterTattooBuilderSkinSnapshot* InSnapshot,
		TFunctionRef<bool(const FGuid&, int32)> InStampTouchesSurface, TArray<FCharacterTattooBuilderSurfacePlan>& OutPlans)
	{
		using namespace CompositionPlan::Private;

		OutPlans.Reset();
		// Snapshot surfaces first (stamps can reach them), then the other surfaces UV layers use, in first-use order.
		TArray<int32> SnapshotIndices;
		if (InSnapshot)
		{
			for (int32 Index = 0; Index < InSnapshot->Surfaces.Num(); ++Index)
			{
				OutPlans.AddDefaulted_GetRef().Surface = InSnapshot->Surfaces[Index]->Surface;
				SnapshotIndices.Add(Index);
			}
		}
		for (const FCharacterTattooBuilderLayer& Layer : InState.Layers)
		{
			if (Layer.Kind == ECharacterTattooBuilderLayerKind::UV && !OutPlans.ContainsByPredicate([&Layer](const FCharacterTattooBuilderSurfacePlan& InPlan) { return InPlan.Surface == Layer.UV.Surface; }))
			{
				OutPlans.AddDefaulted_GetRef().Surface = Layer.UV.Surface;
				SnapshotIndices.Add(INDEX_NONE);
			}
		}

		const FString SnapshotRevision = InSnapshot ? InSnapshot->Revision : FString();
		for (int32 PlanIndex = 0; PlanIndex < OutPlans.Num(); ++PlanIndex)
		{
			FCharacterTattooBuilderSurfacePlan& Plan = OutPlans[PlanIndex];
			uint64 Key = GetTypeHash(Plan.Surface);
			for (int32 StackIndex = 0; StackIndex < InState.Layers.Num(); ++StackIndex)
			{
				const FCharacterTattooBuilderLayer& Layer = InState.Layers[StackIndex];
				if (!Layer.Contributes())
				{
					continue;
				}
				const bool bContributes = Layer.Kind == ECharacterTattooBuilderLayerKind::UV ? Layer.UV.Surface == Plan.Surface
					: SnapshotIndices[PlanIndex] != INDEX_NONE && InStampTouchesSurface(Layer.Id, SnapshotIndices[PlanIndex]);
				if (bContributes)
				{
					Plan.LayerIndices.Add(StackIndex);
					// Order matters (skin_routing ordered contributions): the position in the plan is part of the key.
					Key = HashCombine64(Key, PixelKey(Layer, SnapshotRevision));
				}
			}
			// skin_routing RegionPlan.pixel_key is None without contributions: a fixed key that differs from any planned one.
			Plan.DirtyKey = Plan.LayerIndices.IsEmpty() ? HashCombine64(GetTypeHash(Plan.Surface), 0x5EED5EEDu) : Key;
		}
	}
}
