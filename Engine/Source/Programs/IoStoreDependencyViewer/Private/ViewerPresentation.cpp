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
		const IAssetGraph* Graph)
	{
		if (!AssetInfo.IsValid())
		{
			return FString();
		}

		if (!IsPlaceholderName(AssetInfo->FileName) || !Graph || !AssetInfo->PackageId.IsValid())
		{
			return AssetInfo->FileName;
		}

		// Canonicalize maps the package id to the .utoc entry, and that is the variant carrying
		// the directory-index name -- see FAssetCollection::Canonicalize.
		const TSharedPtr<FIoStoreAssetInfo> Canonical = Graph->FindAssetByPackageId(AssetInfo->PackageId);
		if (Canonical.IsValid() && !IsPlaceholderName(Canonical->FileName))
		{
			return Canonical->FileName;
		}

		return AssetInfo->FileName;
	}

	float ContainerEdgeThickness(int32 Crossings)
	{
		if (Crossings <= 0)
		{
			return MinContainerEdgeThickness;
		}
		// log10 scaled so a decade of weight is a fixed step of thickness, then clamped: the
		// top of the range is reached around a million references, past the heaviest edge seen.
		const float Steps = FMath::LogX(10.0f, static_cast<float>(Crossings));
		return FMath::Clamp(
			MinContainerEdgeThickness + Steps * 1.35f,
			MinContainerEdgeThickness,
			MaxContainerEdgeThickness);
	}

	float SplineCullMargin(float ZoomLevel, float LayoutScale)
	{
		const float StrokeReach = (MaxContainerEdgeThickness * ZoomLevel * 0.5f + StrokeFilterPixels)
			/ FMath::Max(LayoutScale, KINDA_SMALL_NUMBER);
		return FMath::Max(MinCullMarginPixels, SplineBowReach * SplineBowCapPixels * ZoomLevel + StrokeReach);
	}

	bool IsBoxVisible(
		float BoxLeft, float BoxTop, float BoxRight, float BoxBottom,
		float ViewLeft, float ViewTop, float ViewRight, float ViewBottom,
		float Expand)
	{
		// An inverted or empty visible rect means there is nothing to draw into. Checked before
		// expanding, so a zero-area rect cannot be inflated into a visible one.
		if (ViewRight <= ViewLeft || ViewBottom <= ViewTop)
		{
			return false;
		}

		// Normalised so a box given as (right, left) or with a negative size still tests correctly.
		const float Left = FMath::Min(BoxLeft, BoxRight);
		const float Right = FMath::Max(BoxLeft, BoxRight);
		const float Top = FMath::Min(BoxTop, BoxBottom);
		const float Bottom = FMath::Max(BoxTop, BoxBottom);

		return Right >= ViewLeft - Expand
			&& Left <= ViewRight + Expand
			&& Bottom >= ViewTop - Expand
			&& Top <= ViewBottom + Expand;
	}

	bool IsSegmentVisible(
		float StartX, float StartY, float EndX, float EndY,
		float ViewLeft, float ViewTop, float ViewRight, float ViewBottom,
		float Expand)
	{
		if (!IsBoxVisible(StartX, StartY, EndX, EndY, ViewLeft, ViewTop, ViewRight, ViewBottom, Expand))
		{
			return false;
		}

		// Liang-Barsky: clip the segment's parameter range against each side of the grown rect.
		const float DeltaX = EndX - StartX;
		const float DeltaY = EndY - StartY;
		const float Direction[4] = { -DeltaX, DeltaX, -DeltaY, DeltaY };
		const float Distance[4] = {
			StartX - (ViewLeft - Expand), (ViewRight + Expand) - StartX,
			StartY - (ViewTop - Expand), (ViewBottom + Expand) - StartY };

		float Enter = 0.0f;
		float Exit = 1.0f;
		for (int32 Side = 0; Side < 4; ++Side)
		{
			if (Direction[Side] == 0.0f)
			{
				if (Distance[Side] < 0.0f)
				{
					return false;
				}
				continue;
			}
			const float Crossing = Distance[Side] / Direction[Side];
			if (Direction[Side] < 0.0f)
			{
				Enter = FMath::Max(Enter, Crossing);
			}
			else
			{
				Exit = FMath::Min(Exit, Crossing);
			}
			if (Enter > Exit)
			{
				return false;
			}
		}
		return true;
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

	FLinearColor GetContainerNodeColor(bool bSearchMatch)
	{
		return bSearchMatch ? SearchMatchNodeColor : FLinearColor(0.13f, 0.14f, 0.16f);
	}

	EVariantRefresh DecideVariantRefresh(bool bHasSelection, EGraphViewMode ViewMode)
	{
		if (bHasSelection)
		{
			return EVariantRefresh::SelectedAsset;
		}
		const bool bNothingToRebuild =
			ViewMode == EGraphViewMode::SelectedAssetDependencies ||
			ViewMode == EGraphViewMode::ContainerDependencies;
		return bNothingToRebuild ? EVariantRefresh::None : EVariantRefresh::WholeGraph;
	}
}
