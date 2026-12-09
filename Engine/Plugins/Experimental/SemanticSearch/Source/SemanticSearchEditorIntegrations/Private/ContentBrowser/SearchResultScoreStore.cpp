// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContentBrowser/SearchResultScoreStore.h"

#include "AssetRegistry/AssetData.h"
#include "HybridSearchIndex.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"
#include "UserAssetTagEditorUtilities.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::SemanticSearch::ContentBrowser
{

void FSearchResultScoreStore::Set(TArray<int64>&& InEntryIDs, TArray<FAssetScores>&& InEntryScores, FHashTable&& InIDHashTable)
{
	check(InEntryIDs.Num() == InEntryScores.Num());

	EntryIDs = MoveTemp(InEntryIDs);
	EntryScores = MoveTemp(InEntryScores);
	IDHashTable = MoveTemp(InIDHashTable);
}

void FSearchResultScoreStore::Clear()
{
	EntryIDs.Reset();
	EntryScores.Reset();
	// Reset to default-empty FHashTable. Move-assign from a temporary releases
	// the old buffers; cheaper and simpler than reaching for Free() directly.
	IDHashTable = FHashTable();
}

void FSearchResultScoreStore::UpdateMetadata(int64 AssetID, FString&& Caption, TArray<FString>&& Keywords)
{
	const uint32 IDHash = (uint32)MurmurFinalize64((uint64)AssetID);
	for (uint32 idx = IDHashTable.First(IDHash); IDHashTable.IsValid(idx); idx = IDHashTable.Next(idx))
	{
		if (EntryIDs[idx] == AssetID)
		{
			EntryScores[idx].Caption = MoveTemp(Caption);
			EntryScores[idx].Keywords = MoveTemp(Keywords);
			return;
		}
	}
}

const FAssetScores* FSearchResultScoreStore::Find(int64 AssetID) const
{
	const uint32 IDHash = (uint32)MurmurFinalize64((uint64)AssetID);
	for (uint32 idx = IDHashTable.First(IDHash); IDHashTable.IsValid(idx); idx = IDHashTable.Next(idx))
	{
		if (EntryIDs[idx] == AssetID)
		{
			return &EntryScores[idx];
		}
	}
	return nullptr;
}

namespace
{
	// Cosine from squared L2 of unit vectors: cos = 1 - d² / 2.
	float DistanceToSimilarity(float Distance)
	{
		return FMath::Clamp(1.0f - Distance * 0.5f, 0.0f, 1.0f);
	}

	FLinearColor SimilarityToColor(float Similarity)
	{
		// Stops tuned to the empirical cosine distribution, not the theoretical [0,1].
		constexpr float RedStop   = 0.40f;
		constexpr float AmberStop = 0.60f;
		constexpr float GreenStop = 0.80f;

		const FLinearColor Red   = FLinearColor(0.90f, 0.25f, 0.20f);
		const FLinearColor Amber = FLinearColor(0.95f, 0.70f, 0.15f);
		const FLinearColor Green = FLinearColor(0.30f, 0.85f, 0.25f);

		if (Similarity <= RedStop)
		{
			return Red;
		}
		if (Similarity >= GreenStop)
		{
			return Green;
		}
		if (Similarity <= AmberStop)
		{
			const float T = (Similarity - RedStop) / (AmberStop - RedStop);
			return FLinearColor::LerpUsingHSV(Red, Amber, T);
		}
		const float T = (Similarity - AmberStop) / (GreenStop - AmberStop);
		return FLinearColor::LerpUsingHSV(Amber, Green, T);
	}
}

TSharedRef<SWidget> MakeScoreBadgeWidget(const TSharedRef<const FSearchResultScoreStore>& Store, const FAssetData& AssetData)
{
	const int64 AssetID = GetAssetIndexID(AssetData);

	auto VectorVis = [Store, AssetID]() -> EVisibility
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		return (Scores && Scores->VectorDistance >= 0.0f) ? EVisibility::Visible : EVisibility::Collapsed;
	};

	auto VectorText = [Store, AssetID]() -> FText
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		if (!Scores || Scores->VectorDistance < 0.0f)
		{
			return FText::GetEmpty();
		}
		return FText::AsPercent(DistanceToSimilarity(Scores->VectorDistance));
	};

	auto VectorColor = [Store, AssetID]() -> FSlateColor
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		if (!Scores || Scores->VectorDistance < 0.0f)
		{
			return FSlateColor::UseForeground();
		}
		return FSlateColor(SimilarityToColor(DistanceToSimilarity(Scores->VectorDistance)));
	};

	auto BM25Vis = [Store, AssetID]() -> EVisibility
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		return (Scores && Scores->BM25Score > 0.0f) ? EVisibility::Visible : EVisibility::Collapsed;
	};

	// Dark semi-transparent pill so colored text reads on light thumbnails.
	const FSlateBrush* PillBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	TSharedRef<SBorder> Badge = SNew(SBorder)
		.BorderImage(PillBrush)
		.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.55f))
		.Padding(FMargin(3.f, 1.f))
		.Visibility_Lambda([Store, AssetID]() -> EVisibility
		{
			const FAssetScores* Scores = Store->Find(AssetID);
			const bool bAnyHit = Scores && (Scores->VectorDistance >= 0.0f || Scores->BM25Score > 0.0f);
			return bAnyHit ? EVisibility::Visible : EVisibility::Collapsed;
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "TinyText")
				.Visibility_Lambda(VectorVis)
				.Text_Lambda(VectorText)
				.ColorAndOpacity_Lambda(VectorColor)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.f, 0.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "TinyText")
				.Visibility_Lambda(BM25Vis)
				.Text(NSLOCTEXT("SemanticSearch", "BM25Badge", "T"))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.30f, 0.75f, 1.0f)))
				.ToolTipText(NSLOCTEXT("SemanticSearch", "BM25BadgeTooltip", "Keyword match (BM25)"))
			]
		];

	return Badge;
}

TSharedRef<SWidget> MakeScoreToolTipWidget(const TSharedRef<const FSearchResultScoreStore>& Store, const FAssetData& AssetData)
{
	const int64 AssetID = GetAssetIndexID(AssetData);

	// Read user tags from the Asset Registry snapshot (TagsAndValues) — same source the BM25 index
	// uses — rather than loading the asset, so the tooltip shows exactly what was indexed.
	TArray<FString> UserTagStrings;
	for (const auto& Pair : AssetData.TagsAndValues)
	{
		const FString Key = Pair.Key.ToString();
		if (Key.StartsWith(UE::UserAssetTags::UAT_METADATA_PREFIX))
		{
			UserTagStrings.Add(Key.RightChop(UE::UserAssetTags::UAT_METADATA_PREFIX.Len()));
		}
	}
	const EVisibility UserTagsVis = UserTagStrings.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
	const FText UserTagsText = FText::Format(
		NSLOCTEXT("SemanticSearch", "UserTagsRow", "User tags:  {0}"),
		FText::FromString(FString::Join(UserTagStrings, TEXT(" · "))));

	auto Vis = [Store, AssetID]() -> EVisibility
	{
		return Store->Find(AssetID) ? EVisibility::Visible : EVisibility::Collapsed;
	};

	auto MetricsText = [Store, AssetID]() -> FText
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		if (!Scores)
		{
			return FText::GetEmpty();
		}
		TArray<FString> Parts;
		if (Scores->VectorDistance >= 0.0f)
		{
			const float Sim = DistanceToSimilarity(Scores->VectorDistance);
			Parts.Add(FText::AsPercent(Sim).ToString());
			Parts.Add(FString::Printf(TEXT("d² %.2f"), Scores->VectorDistance));
		}
		if (Scores->BM25Score > 0.0f)
		{
			Parts.Add(FString::Printf(TEXT("BM25 %.2f"), Scores->BM25Score));
		}
		return FText::FromString(FString::Join(Parts, TEXT("  ·  ")));
	};

	auto CaptionVis = [Store, AssetID]() -> EVisibility
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		return (Scores && !Scores->Caption.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
	};

	auto CaptionText = [Store, AssetID]() -> FText
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		return (Scores && !Scores->Caption.IsEmpty())
			? FText::FromString(Scores->Caption)
			: FText::GetEmpty();
	};

	auto KeywordsVis = [Store, AssetID]() -> EVisibility
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		return (Scores && Scores->Keywords.Num() > 0) ? EVisibility::Visible : EVisibility::Collapsed;
	};

	auto KeywordsText = [Store, AssetID]() -> FText
	{
		const FAssetScores* Scores = Store->Find(AssetID);
		if (!Scores || Scores->Keywords.Num() == 0)
		{
			return FText::GetEmpty();
		}
		return FText::FromString(FString::Join(Scores->Keywords, TEXT(" · ")));
	};

	return SNew(SVerticalBox)
		.Visibility_Lambda(Vis)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.TextStyle(FAppStyle::Get(), "TinyText")
			.Text_Lambda(MetricsText)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Visibility_Lambda(CaptionVis)
			.Text_Lambda(CaptionText)
			.AutoWrapText(true)
			.WrapTextAt(340.f)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.TextStyle(FAppStyle::Get(), "TinyText")
			.Visibility_Lambda(KeywordsVis)
			.Text_Lambda(KeywordsText)
			.AutoWrapText(true)
			.WrapTextAt(340.f)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.TextStyle(FAppStyle::Get(), "TinyText")
			.Visibility(UserTagsVis)
			.Text(UserTagsText)
			.AutoWrapText(true)
			.WrapTextAt(340.f)
			.ColorAndOpacity(FStyleColors::AccentBlue)
		];
}

}
