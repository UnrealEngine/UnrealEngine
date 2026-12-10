// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SUserAssetTagBrowserSelectedAssetDetails.h"

#include "UserAssetTagEditorUtilities.h"
#include "SlateOptMacros.h"
#include "TaggedAssetBrowserEditorStyle.h"
#include "Styling/SlateIconFinder.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SAssetPreviewMovie.h"
#include "Widgets/SNullWidget.h"
#include "HAL/PlatformApplicationMisc.h"

#define LOCTEXT_NAMESPACE "SUserSelectedAssetPreview"

TMap<UClass*, FAssetDetailsDisplayInfo> FTaggedAssetBrowserDetailsDisplayDatabase::Data;

FSoftObjectPath UE::TaggedAssetBrowser::GetPreviewMoviePathFromAssetTag(const FAssetData& AssetData, FName TagName)
{
	FString PreviewMoviePathString;
	if(AssetData.GetTagValue(TagName, PreviewMoviePathString))
	{
		return FSoftObjectPath(PreviewMoviePathString);
	}

	return FSoftObjectPath();
}



void FTaggedAssetBrowserDetailsDisplayDatabase::RegisterClass(UClass* Class, FAssetDetailsDisplayInfo ClassInfo)
{
	Data.Add(Class, ClassInfo);
}

void SUserAssetTag::Construct(const FArguments& InArgs, const FName& InUserAssetTag)
{
	UserAssetTag = InUserAssetTag;
	OnAssetTagActivated = InArgs._OnAssetTagActivated;
	OnAssetTagActivatedTooltip = InArgs._OnAssetTagActivatedTooltip;
	
	TOptional<FText> Description;
	TOptional<FLinearColor> Color;
	
	if(OnAssetTagActivated.IsBound() && OnAssetTagActivatedTooltip.IsSet())
	{
		FText TooltipText = FText::FormatOrdered(FText::AsCultureInvariant("{0}{1}"), Description.Get(FText::GetEmpty()),
			OnAssetTagActivatedTooltip.GetValue());

		SetToolTipText(TooltipText);
	}
	else
	{
		SetToolTipText(Description.Get(FText::GetEmpty()));
	}

	TSharedPtr<SWidget> ContentWidget = nullptr;

	TSharedRef<STextBlock> DisplayNameWidget = SNew(STextBlock)
		.Text(FText::FromName(UserAssetTag))
		.TextStyle(&FTaggedAssetBrowserEditorStyle::Get().GetWidgetStyle<FTextBlockStyle>("TaggedAssetBrowser.AssetTag.Text"));

	if(OnAssetTagActivated.IsBound())
	{
		ContentWidget = SNew(SButton)
		.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>("HoverHintOnly"))
		.OnClicked(this, &SUserAssetTag::OnClicked)
		[
			DisplayNameWidget
		];
	}
	else
	{
		ContentWidget = DisplayNameWidget;
	}
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTaggedAssetBrowserEditorStyle::Get().GetBrush("TaggedAssetBrowser.AssetTag.OuterBorder"))
		.BorderBackgroundColor(Color.Get(FLinearColor::Gray))
		.Padding(1.f)
		[
			SNew(SBorder)
			.BorderImage(FTaggedAssetBrowserEditorStyle::Get().GetBrush("TaggedAssetBrowser.AssetTag.InnerBorder"))
			.Padding(8.f, 2.f)
			[
				ContentWidget.ToSharedRef()
			]
		]
	];
}

FReply SUserAssetTag::OnClicked() const
{
	OnAssetTagActivated.ExecuteIfBound(UserAssetTag);
	return FReply::Handled();
}

void SUserAssetTagRow::Construct(const FArguments& InArgs, const FAssetData& Asset)
{
	using namespace UE::UserAssetTags;
	
	TSharedRef<SWrapBox> AssetTagRow = SNew(SWrapBox).UseAllottedSize(true);
	
	for(const FName& UserAssetTag : UE::UserAssetTags::GetUserAssetTagsForAssetData(Asset))
	{			
		AssetTagRow->AddSlot()
		.Padding(2.f)
		[
			SNew(SUserAssetTag, UserAssetTag)
			.OnAssetTagActivated(InArgs._OnAssetTagActivated)
			.OnAssetTagActivatedTooltip(InArgs._OnAssetTagActivatedTooltip)
		];
	}

	SetVisibility(AssetTagRow->GetChildren()->Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed);
	
	ChildSlot
	[
		AssetTagRow
	];
}

void SUserAssetTagBrowserSelectedAssetDetails::Construct(const FArguments& InArgs, const FAssetData& Asset)
{
	AssetData = Asset;
	
	ShowThumbnailSlot = InArgs._ShowThumbnailSlotWidget;
	OnConfigureThumbnailSlotDelegate = InArgs._OnConfigureThumbnailSlot;
	OnAssetTagActivated = InArgs._OnAssetTagActivated;
	OnAssetTagActivatedTooltip = InArgs._OnAssetTagActivatedTooltip;
	PreviewMoviePlayer = InArgs._PreviewMoviePlayer;
	OnGetPreviewMoviePathDelegate = InArgs._OnGetPreviewMoviePath;

	// Build the optional sections once; each slot's visibility is driven by whether its cached widget is valid.
	DescriptionWidget = CreateDescriptionWidget();
	OptionalPropertiesWidget = CreateOptionalPropertiesList();
	CustomWidget = CreateCustomWidget();

	// The thumbnail slot is configured after construction so a registrant can own it entirely (content + size).
	SVerticalBox::FSlot* ThumbnailSlot = nullptr;

	ChildSlot
	[
		SNew(SBox)
		.MinDesiredWidth(200.f)
		.MaxDesiredWidth(450.f)
		.Padding(11.5f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Expose(ThumbnailSlot)
			[
				SNullWidget::NullWidget
			]
			// The thumbnail and the asset's name and type stay put.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f)
			[
				CreateTitleWidget()
			]
			// Everything else shares one scroll box, taking the height the pinned rows leave rather than adding to it.
			// That is what stops the panel overflowing: otherwise its height is just the sum of its parts, so a tall
			// thumbnail -- a live preview viewport, say -- plus a long property list draws over whatever the owner
			// placed beneath the panel. One scroll box for the whole remainder, so no two of them compete for the wheel.
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 6.f)
					[
						SNew(SBox)
						.Visibility(this, &SUserAssetTagBrowserSelectedAssetDetails::GetDescriptionVisibility)
						.MaxDesiredWidth(InArgs._MaxDesiredDescriptionWidth)
						[
							DescriptionWidget.IsValid() ? DescriptionWidget.ToSharedRef() : SNullWidget::NullWidget
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 6.f)
					[
						SNew(SBox)
						.Visibility(this, &SUserAssetTagBrowserSelectedAssetDetails::GetOptionalPropertiesVisibility)
						.MaxDesiredWidth(InArgs._MaxDesiredPropertiesWidth)
						[
							OptionalPropertiesWidget.IsValid() ? OptionalPropertiesWidget.ToSharedRef() : SNullWidget::NullWidget
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 6.f)
					[
						SNew(SBox)
						.Visibility(this, &SUserAssetTagBrowserSelectedAssetDetails::GetCustomWidgetVisibility)
						[
							CustomWidget.IsValid() ? CustomWidget.ToSharedRef() : SNullWidget::NullWidget
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 6.f)
					[
						CreatePathWidget()
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 6.f)
					[
						CreateAssetTagRow()
					]
				]
			]
		]
	];
	// Hand the thumbnail slot to a registrant if one is bound; otherwise fall back to the default fixed-size thumbnail.
	if (ThumbnailSlot)
	{
		if (OnConfigureThumbnailSlotDelegate.IsBound())
		{
			OnConfigureThumbnailSlotDelegate.Execute(*ThumbnailSlot, AssetData);
		}
		else
		{
			const TSharedPtr<SWidget> PreviewMovieWidget = CreatePreviewMovieWidget();

			ThumbnailSlot->SetAutoHeight();
			ThumbnailSlot->SetHorizontalAlignment(HAlign_Fill);
			ThumbnailSlot->SetVerticalAlignment(VAlign_Fill);
			ThumbnailSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 22.f));
			ThumbnailSlot->AttachWidget(
				SNew(SBox)
				.WidthOverride(256.f)
				.HeightOverride(192.f)
				.Visibility(ShowThumbnailSlot)
				[
					PreviewMovieWidget.IsValid() ? PreviewMovieWidget.ToSharedRef() : CreateAssetThumbnailWidget()
				]);
		}
	}
}

FReply SUserAssetTagBrowserSelectedAssetDetails::CopyAssetPathToClipboard() const
{
	FPlatformApplicationMisc::ClipboardCopy(*AssetData.PackagePath.ToString());
	return FReply::Handled();
}

TSharedRef<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateAssetThumbnailWidget()
{
	CurrentAssetThumbnail = MakeShared<FAssetThumbnail>(AssetData, 256.f, 256.f, UThumbnailManager::Get().GetSharedThumbnailPool());
	FAssetThumbnailConfig Config;
	Config.bAllowRealTimeOnHovered = false;
	
	return SNew(SScaleBox)
		.Stretch(EStretch::ScaleToFill)
		[
			CurrentAssetThumbnail->MakeThumbnailWidget(Config)
		];
}

TSharedPtr<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreatePreviewMovieWidget()
{
	const TSharedPtr<UE::TaggedAssetBrowser::FAssetPreviewMoviePlayer> MoviePlayer = PreviewMoviePlayer.Pin();
	if(MoviePlayer.IsValid() == false)
	{
		return nullptr;
	}

	const FSoftObjectPath PreviewMoviePath = OnGetPreviewMoviePathDelegate.IsBound()
		? OnGetPreviewMoviePathDelegate.Execute(AssetData)
		: UE::TaggedAssetBrowser::GetPreviewMoviePathFromAssetTag(AssetData);

	if(UE::TaggedAssetBrowser::FAssetPreviewMoviePlayer::IsPlayableMovie(PreviewMoviePath) == false)
	{
		return nullptr;
	}

	return SNew(UE::TaggedAssetBrowser::SAssetPreviewMovie, MoviePlayer.ToSharedRef())
		.MoviePath(PreviewMoviePath);
}

TSharedRef<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateTitleWidget()
{
	return SNew(SVerticalBox)
	+ SVerticalBox::Slot()
	.AutoHeight()
	.HAlign(HAlign_Left)
	.Padding(2.f)
	[
		SNew(STextBlock)
		.Text(FText::FromName(AssetData.AssetName))
		.TextStyle(&FTaggedAssetBrowserEditorStyle::Get().GetWidgetStyle<FTextBlockStyle>("TaggedAssetBrowser.AssetTitle"))
	]
	+ SVerticalBox::Slot()
	.AutoHeight()
	.HAlign(HAlign_Left)
	.Padding(2.f)
	[
		CreateTypeWidget()
	];
}

TSharedRef<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateTypeWidget()
{
	return SNew(SHorizontalBox)
	+ SHorizontalBox::Slot()
	.AutoWidth()
	.Padding(2.f)
	[
		SNew(SImage)
		.Image(FSlateIconFinder::FindIconForClass(AssetData.GetClass()).GetIcon())
	]
	+ SHorizontalBox::Slot()
	.AutoWidth()
	[
		SNew(STextBlock)
		.Text(AssetData.GetClass()->GetDisplayNameText())
		.TextStyle(&FTaggedAssetBrowserEditorStyle::Get().GetWidgetStyle<FTextBlockStyle>("TaggedAssetBrowser.AssetType"))
	];
}

TSharedRef<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreatePathWidget()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Path", "Path"))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
		]
		+ SHorizontalBox::Slot()
		.Padding(5.f, 0.f)
		[
			SNew(SSpacer)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(STextBlock)
			.Text(FText::FromName(AssetData.PackagePath))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			.AutoWrapText(true)
		];
}

TSharedPtr<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateDescriptionWidget()
{
	if(FTaggedAssetBrowserDetailsDisplayDatabase::Data.Contains(AssetData.GetClass()) && FTaggedAssetBrowserDetailsDisplayDatabase::Data[AssetData.GetClass()].GetDescriptionDelegate.IsBound())
	{
		const FText Description = FTaggedAssetBrowserDetailsDisplayDatabase::Data[AssetData.GetClass()].GetDescriptionDelegate.Execute(AssetData);
		if(!Description.IsEmpty())
		{
			return SNew(STextBlock)
				.AutoWrapText(true)
				.Text(Description);
		}
	}

	return nullptr;
}

EVisibility SUserAssetTagBrowserSelectedAssetDetails::GetDescriptionVisibility() const
{
	return DescriptionWidget.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedPtr<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateOptionalPropertiesList()
{
	if(!FTaggedAssetBrowserDetailsDisplayDatabase::Data.Contains(AssetData.GetClass()))
	{
		return nullptr;
	}

	TSharedRef<SVerticalBox> Result = SNew(SVerticalBox);

	for(const FDisplayedPropertyData& DisplayedProperty : FTaggedAssetBrowserDetailsDisplayDatabase::Data[AssetData.GetClass()].DisplayedProperties)
	{
		if(DisplayedProperty.ShouldDisplayPropertyDelegate.IsBound() && !DisplayedProperty.ShouldDisplayPropertyDelegate.Execute(AssetData))
		{
			continue;
		}

		TSharedRef<SHorizontalBox> DisplayedPropertyBox = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.AutoWidth()
			[
				DisplayedProperty.NameWidgetDelegate.Execute(AssetData)
			]
			+ SHorizontalBox::Slot()
			[
				SNew(SBox)
				.MinDesiredWidth(20.f)
				[
					SNew(SSpacer)
				]
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Right)
			.FillContentWidth(2.f)
			[
				DisplayedProperty.ValueWidgetDelegate.Execute(AssetData)
			];

		Result->AddSlot()
		.AutoHeight()
		.Padding(10.f, 3.f)
		[
			DisplayedPropertyBox
		];

		Result->AddSlot()
		.AutoHeight()
		.Padding(10.f, 3.f)
		[
			SNew(SSeparator)
			.Orientation(Orient_Horizontal)
			.SeparatorImage(FTaggedAssetBrowserEditorStyle::Get().GetBrush("TaggedAssetBrowser.PropertySeparator"))
			.Thickness(1.f)
		];
	}

	if(Result->NumSlots() == 0)
	{
		return nullptr;
	}

	return Result;
}

EVisibility SUserAssetTagBrowserSelectedAssetDetails::GetOptionalPropertiesVisibility() const
{
	return OptionalPropertiesWidget.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedPtr<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateCustomWidget()
{
	// A class with no database entry (or one that doesn't register a custom widget) has no section here.
	if(FTaggedAssetBrowserDetailsDisplayDatabase::Data.Contains(AssetData.GetClass()) && FTaggedAssetBrowserDetailsDisplayDatabase::Data[AssetData.GetClass()].GetCustomWidgetDelegate.IsBound())
	{
		return FTaggedAssetBrowserDetailsDisplayDatabase::Data[AssetData.GetClass()].GetCustomWidgetDelegate.Execute(AssetData);
	}

	return nullptr;
}

EVisibility SUserAssetTagBrowserSelectedAssetDetails::GetCustomWidgetVisibility() const
{
	return CustomWidget.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedRef<SWidget> SUserAssetTagBrowserSelectedAssetDetails::CreateAssetTagRow()
{
	return SNew(SUserAssetTagRow, AssetData)
		.OnAssetTagActivated(OnAssetTagActivated)
		.OnAssetTagActivatedTooltip(OnAssetTagActivatedTooltip);
}	



#undef LOCTEXT_NAMESPACE
