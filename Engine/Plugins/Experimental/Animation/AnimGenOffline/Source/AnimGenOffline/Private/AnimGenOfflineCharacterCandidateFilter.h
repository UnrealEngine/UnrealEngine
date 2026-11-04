// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

struct FAssetData;
class IAssetRegistry;

namespace UE::AnimGenOffline
{
	class FAnimGenOfflineCharacterCandidateFilter
	{
	public:
		FAnimGenOfflineCharacterCandidateFilter();
		~FAnimGenOfflineCharacterCandidateFilter();

		// The module retains this cache across dialogs. Saved character assets invalidate it.
		void RebuildIfNeeded(IAssetRegistry& AssetRegistry);
		bool IsActorBlueprint(const FAssetData& Asset) const;
		bool IsLikelyCharacter(const FAssetData& Asset) const;

		// Walk only mesh and candidate Blueprint references, without loading character assets.
		static TSet<FName> FindLikelyPackages(
			const TSet<FName>& BlueprintPackages,
			const TSet<FName>& SeedPackages,
			TFunctionRef<void(FName, TArray<FName>&)> GetReferencers);

	private:
		void InvalidateForAsset(const FAssetData& Asset);
		void Rebuild(IAssetRegistry& AssetRegistry);
		TSet<FName> LikelyPackages;
		bool bDirty = true;
		FDelegateHandle AssetAddedHandle;
		FDelegateHandle AssetRemovedHandle;
		FDelegateHandle AssetUpdatedHandle;
		FDelegateHandle AssetRenamedHandle;
		FDelegateHandle FilesLoadedHandle;
	};
}
