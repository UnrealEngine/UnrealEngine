// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewerPresentation.h"

namespace IoStoreViewer
{
	namespace
	{
		// Both load paths fall back to this exact form when a container cannot name a chunk
		// (ContainerLoadTask.cpp and OnDemandContainerLoadTask.h).
		bool IsPlaceholderName(const FString& Name)
		{
			return Name.IsEmpty() || Name.StartsWith(TEXT("Chunk_"));
		}
	}

	FString GetDisplayFileName(
		const TSharedPtr<FIoStoreAssetInfo>& AssetInfo,
		const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>* PackageIdToAsset)
	{
		if (!AssetInfo.IsValid())
		{
			return FString();
		}

		if (!IsPlaceholderName(AssetInfo->FileName) || !PackageIdToAsset || !AssetInfo->PackageId.IsValid())
		{
			return AssetInfo->FileName;
		}

		// Canonicalize puts the .utoc entry here, and that is the variant carrying the
		// directory-index name -- see FAssetCollection::Canonicalize.
		if (const TSharedPtr<FIoStoreAssetInfo>* Canonical = PackageIdToAsset->Find(AssetInfo->PackageId))
		{
			if (Canonical->IsValid() && !IsPlaceholderName((*Canonical)->FileName))
			{
				return (*Canonical)->FileName;
			}
		}

		return AssetInfo->FileName;
	}

	FLinearColor GetContainerVariantColor(const TSharedPtr<FIoStoreAssetInfo>& AssetInfo)
	{
		if (!AssetInfo.IsValid())
		{
			return FLinearColor(0.7f, 0.7f, 0.7f);
		}
		return AssetInfo->IsOnDemandContainer()
			? FLinearColor(0.78f, 0.55f, 1.0f)   // Purple-ish for .uondemandtoc
			: FLinearColor(1.0f, 0.62f, 0.55f);  // Salmon for .utoc / resident
	}

	EVariantRefresh DecideVariantRefresh(bool bHasSelection, EGraphViewMode ViewMode)
	{
		if (bHasSelection)
		{
			return EVariantRefresh::SelectedAsset;
		}
		return ViewMode == EGraphViewMode::SelectedAssetDependencies
			? EVariantRefresh::None
			: EVariantRefresh::WholeGraph;
	}
}
