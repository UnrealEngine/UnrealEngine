// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SAnimParityPanelWidgets.h"

#include "AnimParityComponent.h"
#include "AnimParityPoseDiff.h"
#include "Animation/AnimInstance.h"
#include "AssetRegistry/AssetData.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Module/AnimNextModule.h"
#include "PropertyCustomizationHelpers.h"
#include "ReferenceSkeleton.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AnimParityPanelWidgets"

namespace UE::AnimParity::Editor
{

namespace
{
	constexpr float ReadoutIntervalSeconds = 0.1f;
	constexpr int32 TileValueFontSize = 16;

	FText FormatMetric(float InValue, const FText& InUnit)
	{
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 1;
		Options.MaximumFractionalDigits = 1;
		return FText::Format(LOCTEXT("MetricValue", "{0} {1}"), FText::AsNumber(InValue, &Options), InUnit);
	}
}

TSharedRef<SWidget> MakePanelSection(const FText& InTitle, const TSharedRef<SWidget>& InContent)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
			.Padding(FMargin(8.0f, 5.0f))
			[
				SNew(STextBlock)
				.Text(InTitle)
				.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(FMargin(8.0f, 6.0f))
			[
				InContent
			]
		];
}

const FSlateBrush* GetPanelCardBrush()
{
	static const FSlateRoundedBoxBrush CardBrush(FStyleColors::Recessed, 4.0f);
	return &CardBrush;
}

void SAnimParitySystemCard::Construct(const FArguments& InArgs, FAnimParitySideSettings& InSettings)
{
	Settings = &InSettings;
	OnChanged = InArgs._OnChanged;
	for (const ESystemKind Kind : InArgs._Kinds)
	{
		Kinds.Add(MakeShared<ESystemKind>(Kind));
	}

	const TSharedRef<SWidget> Pickers = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SComboBox<TSharedPtr<ESystemKind>>)
			.OptionsSource(&Kinds)
			.OnGenerateWidget_Lambda([](TSharedPtr<ESystemKind> InKind)
			{
				return SNew(STextBlock).Text(GetKindLabel(*InKind));
			})
			.OnSelectionChanged_Lambda([this](TSharedPtr<ESystemKind> InKind, ESelectInfo::Type InSelectInfo)
			{
				if (InKind)
				{
					Settings->Kind = *InKind;
					OnChanged.ExecuteIfBound();
				}
			})
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return GetKindLabel(Settings->Kind); })
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return Settings->Kind == ESystemKind::AnimBlueprint ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(SClassPropertyEntryBox)
				.MetaClass(UAnimInstance::StaticClass())
				.AllowNone(true)
				.SelectedClass_Lambda([this]() -> const UClass* { return Settings->AnimClass.Get(); })
				.OnSetClass_Lambda([this](const UClass* InClass)
				{
					Settings->AnimClass = TSoftClassPtr<UAnimInstance>(FSoftObjectPath(InClass));
					OnChanged.ExecuteIfBound();
				})
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return Settings->Kind == ESystemKind::UAFSystem ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UUAFSystem::StaticClass())
				.AllowClear(true)
				.DisplayThumbnail(false)
				.ObjectPath_Lambda([this]() { return Settings->UAFSystem.ToSoftObjectPath().ToString(); })
				.OnObjectChanged_Lambda([this](const FAssetData& InAsset)
				{
					Settings->UAFSystem = TSoftObjectPtr<UUAFSystem>(InAsset.GetSoftObjectPath());
					OnChanged.ExecuteIfBound();
				})
			]
		];

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(GetPanelCardBrush())
		.Padding(0.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(InArgs._Accent)
				.Padding(FMargin(1.5f, 0.0f))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(FMargin(8.0f, 6.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(InArgs._Title)
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(InArgs._Accent)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 1.0f, 0.0f, 6.0f)
				[
					SNew(STextBlock)
					.Text(InArgs._Subtitle)
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(FStyleColors::Foreground)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					Pickers
				]
			]
		]
	];
}

FText SAnimParitySystemCard::GetKindLabel(ESystemKind InKind)
{
	switch (InKind)
	{
	case ESystemKind::AnimBlueprint:
		return LOCTEXT("KindAnimBlueprint", "Animation Blueprint");
	case ESystemKind::UAFOwnerComponents:
		return LOCTEXT("KindUAFOwner", "UAF components on the actor");
	case ESystemKind::UAFSystem:
		return LOCTEXT("KindUAFSystem", "UAF System");
	case ESystemKind::Detect:
	default:
		return LOCTEXT("KindDetect", "Whatever animates the mesh now");
	}
}

void SAnimParityLiveReadout::Construct(const FArguments& InArgs)
{
	GetComparison = InArgs._Comparison;
	ClearTiles();
	RegisterActiveTimer(ReadoutIntervalSeconds, FWidgetActiveTimerDelegate::CreateSP(this, &SAnimParityLiveReadout::Update));

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 3.0f, 0.0f)
			[
				MakeTile(LOCTEXT("MaxMarkerCaption", "Max marker error"), ETile::MaxMarker)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(3.0f, 0.0f)
			[
				MakeTile(LOCTEXT("MaxLocalCaption", "Max local error"), ETile::MaxLocal)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(3.0f, 0.0f)
			[
				MakeTile(LOCTEXT("MaxRotationCaption", "Max rotation error"), ETile::MaxRotation)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(3.0f, 0.0f, 0.0f, 0.0f)
			[
				MakeTile(LOCTEXT("RootOffsetCaption", "Root offset"), ETile::RootOffset)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 6.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.Text_Lambda([this]() { return NoteText; })
		]
	];
}

TSharedRef<SWidget> SAnimParityLiveReadout::MakeTile(const FText& InCaption, ETile InTile)
{
	const FTile* const Tile = &Tiles[static_cast<int32>(InTile)];
	return SNew(SBorder)
		.BorderImage(GetPanelCardBrush())
		.Padding(FMargin(10.0f, 8.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InCaption)
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.ColorAndOpacity(FStyleColors::Foreground)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text_Lambda([Tile]() { return Tile->Value; })
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", TileValueFontSize))
				.ColorAndOpacity(FStyleColors::ForegroundHeader)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text_Lambda([Tile]() { return Tile->Detail; })
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.ColorAndOpacity(FStyleColors::AccentBlue)
			]
		];
}

void SAnimParityLiveReadout::ClearTiles()
{
	for (FTile& Tile : Tiles)
	{
		Tile.Value = LOCTEXT("NoValue", "-");
		Tile.Detail = FText::GetEmpty();
	}
	NoteText = LOCTEXT("ReadoutIdle", "Values appear while a comparison runs. Scrub in the Rewind Debugger for the history.");
}

EActiveTimerReturnType SAnimParityLiveReadout::Update(double InCurrentTime, float InDeltaTime)
{
	const UAnimParityComponent* const Component = GetComparison.IsBound() ? GetComparison.Execute() : nullptr;
	const USkeletalMeshComponent* const BaselineMesh = Component ? Component->GetBaselineMesh() : nullptr;
	const USkeletalMeshComponent* const ShadowMesh = Component ? Component->GetShadowMesh() : nullptr;
	if (Component == nullptr || !Component->IsComparing() || BaselineMesh == nullptr || ShadowMesh == nullptr)
	{
		ClearTiles();
		return EActiveTimerReturnType::Continue;
	}

	const USkinnedAsset* const MeshAsset = BaselineMesh->GetSkinnedAsset();
	if (MeshAsset && ParentIndicesMesh.Get() != MeshAsset)
	{
		const FReferenceSkeleton& RefSkeleton = MeshAsset->GetRefSkeleton();
		ParentIndices.SetNum(RefSkeleton.GetNum());
		for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
		{
			ParentIndices[BoneIndex] = RefSkeleton.GetParentIndex(BoneIndex);
		}
		ParentIndicesMesh = MeshAsset;
	}

	FPoseDivergence Divergence;
	ComparePoses(BaselineMesh->GetComponentSpaceTransforms(), ShadowMesh->GetComponentSpaceTransforms(), ParentIndices, Divergence);
	if (Divergence.bHasNaN)
	{
		ClearTiles();
		NoteText = LOCTEXT("ReadoutNaN", "A pose holds NaN transforms, so the current frame is unmeasured.");
		return EActiveTimerReturnType::Continue;
	}

	auto GetBoneText = [BaselineMesh](int32 InBoneIndex)
	{
		return InBoneIndex == INDEX_NONE ? FText::GetEmpty() : FText::FromName(BaselineMesh->GetBoneName(InBoneIndex));
	};
	const FText CentimetersUnit = LOCTEXT("CentimetersUnit", "cm");
	const FText DegreesUnit = LOCTEXT("DegreesUnit", "deg");
	Tiles[static_cast<int32>(ETile::MaxMarker)] = { FormatMetric(Divergence.MaxMarkerErrorCm, CentimetersUnit), GetBoneText(Divergence.WorstMarkerBone) };
	Tiles[static_cast<int32>(ETile::MaxLocal)] = { FormatMetric(Divergence.MaxLocalMarkerErrorCm, CentimetersUnit), GetBoneText(Divergence.WorstLocalMarkerBone) };
	Tiles[static_cast<int32>(ETile::MaxRotation)] = { FormatMetric(Divergence.MaxRotationErrorDegrees, DegreesUnit), GetBoneText(Divergence.WorstRotationBone) };
	Tiles[static_cast<int32>(ETile::RootOffset)] = { FormatMetric(Divergence.RootOffsetTranslationCm, CentimetersUnit), FormatMetric(Divergence.RootOffsetRotationDegrees, DegreesUnit) };
	NoteText = Divergence.bBoneCountMismatch
		? LOCTEXT("ReadoutMismatch", "The two meshes have different bone counts, so only the shared bones are compared.")
		: LOCTEXT("ReadoutLive", "Current frame. Scrub in the Rewind Debugger for the history and the per-bone table.");
	return EActiveTimerReturnType::Continue;
}

} // namespace UE::AnimParity::Editor

#undef LOCTEXT_NAMESPACE
