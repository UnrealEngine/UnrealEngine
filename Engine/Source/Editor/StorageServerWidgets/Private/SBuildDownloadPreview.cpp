// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SBuildDownloadPreview.h"

#include "BuildDownloadSpaceEstimator.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "BuildDownloadPreview"

void SBuildDownloadPreview::Construct(const FArguments& InArgs)
{
	SpaceEstimator = InArgs._SpaceEstimator;
	BuildServiceInstance = InArgs._BuildServiceInstance;
	OnGatherRows = InArgs._OnGatherRows;
	CanRemoveRows = InArgs._CanRemoveRows;

	if (!SpaceEstimator)
	{
		SpaceEstimator = MakeShared<FBuildDownloadSpaceEstimator>();
	}

	FOnTextCommitted OnDestinationCommitted = InArgs._OnDestinationCommitted;
	FSimpleDelegate OnBrowse = InArgs._OnBrowse;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			// Sets the destination of the currently selected build type, like the one in the main view
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 8.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.Text(LOCTEXT("PreviewChangeDestinationLabel", "Destination folder:"))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SEditableTextBox)
				.HintText(InArgs._DestinationHintText)
				.Text(InArgs._DestinationText)
				.OnTextCommitted_Lambda([this, OnDestinationCommitted](const FText& NewText, ETextCommit::Type CommitType)
				{
					OnDestinationCommitted.ExecuteIfBound(NewText, CommitType);
					Refresh();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("PreviewBrowseButton", "Browse"))
				.Visibility(InArgs._BrowseVisibility)
				.OnClicked_Lambda([this, OnBrowse]()
				{
					OnBrowse.ExecuteIfBound();
					Refresh();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SAssignNew(SpaceBox, SVerticalBox)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SAssignNew(SummaryText, STextBlock)
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				SAssignNew(RowList, SVerticalBox)
			]
		]
	];

	Refresh();
}

void SBuildDownloadPreview::Refresh()
{
	TArray<FBuildDownloadPreviewRow> Rows;
	if (OnGatherRows.IsBound())
	{
		Rows = OnGatherRows.Execute();
	}

	TWeakPtr<SBuildDownloadPreview> WeakThis = StaticCastSharedRef<SBuildDownloadPreview>(AsShared());

	struct FVolumeNeed
	{
		uint64 ExpectedBytes = 0;
		uint64 FreeBytes = 0;
	};
	TMap<FString, FVolumeNeed> VolumeNeeds;
	uint64 TotalBytes = 0;
	int32 NumQueued = 0;
	int32 NumSizePending = 0;
	int32 NumSizeUnknown = 0;
	int32 NumOplogs = 0;

	RowList->ClearChildren();
	for (FBuildDownloadPreviewRow& Row : Rows)
	{
		const bool bIsQueued = (bool)Row.RemoveFromQueue;
		if (bIsQueued)
		{
			++NumQueued;
		}

		// Size of the build, from the cache or requested from the service
		FText SizeText;
		if (Row.bIsOplog)
		{
			// Oplog storage is deduplicated, so a size estimate is slow to produce and says little about the space needed
			SizeText = LOCTEXT("PreviewSizeOplog", "Not estimated for cook snapshots");
			++NumOplogs;
		}
		else
		{
			// The destination volume is listed whether or not the size is known yet
			FVolumeNeed* Need = nullptr;
			FDestinationDiskSpace Space;
			if (Row.bIsAvailable && FBuildDownloadSpaceEstimator::GetDestinationDiskSpace(Row.DestinationPath, Space))
			{
				Need = &VolumeNeeds.FindOrAdd(FBuildDownloadSpaceEstimator::GetVolumeKey(Space.ResolvedPath));
				Need->FreeBytes = Space.FreeBytes;
			}

			TOptional<uint64> Size = SpaceEstimator->GetCachedDownloadSize(Row.BuildId, Row.PartNames);
			if (Size.IsSet())
			{
				SizeText = FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(*Size));
				TotalBytes += *Size;
				if (Need)
				{
					Need->ExpectedBytes += *Size;
				}
			}
			else if (!Row.bIsAvailable || !BuildServiceInstance || FailedSizes.Contains(Row.BuildId))
			{
				SizeText = LOCTEXT("PreviewSizeUnknown", "Unknown");
				++NumSizeUnknown;
			}
			else
			{
				SizeText = LOCTEXT("PreviewSizeCalculating", "Calculating...");
				++NumSizePending;
				if (!RequestedSizes.Contains(Row.BuildId))
				{
					RequestedSizes.Add(Row.BuildId);
					const FCbObjectId BuildId = Row.BuildId;
					SpaceEstimator->EstimateDownloadSize(BuildServiceInstance, Row.Namespace, Row.Bucket, BuildId, Row.PartNames,
						[WeakThis, BuildId](bool bSuccess, uint64)
						{
							if (TSharedPtr<SBuildDownloadPreview> This = WeakThis.Pin())
							{
								if (!bSuccess)
								{
									This->FailedSizes.Add(BuildId);
								}
								This->Refresh();
							}
						});
				}
			}
		}

		auto MakeLabel = [](const FText& Label)
		{
			return SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.Text(Label);
		};

		// Queued rows can be removed from the queue; the rest come from the current selection
		TSharedRef<SWidget> RemoveButton = SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.IsEnabled_Lambda([this, bIsQueued]()
			{
				return bIsQueued && CanRemoveRows.Get();
			})
			.ToolTipText(bIsQueued ? LOCTEXT("PreviewRemoveTooltip", "Remove from the download queue") : LOCTEXT("PreviewRemoveUnqueuedTooltip", "Not in the queue. Uncheck the build in the main view to leave it out."))
			.OnClicked_Lambda([WeakThis, RemoveFromQueue = Row.RemoveFromQueue]()
			{
				if (TSharedPtr<SBuildDownloadPreview> This = WeakThis.Pin())
				{
					if (RemoveFromQueue)
					{
						RemoveFromQueue();
					}
					This->Refresh();
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.X"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			];

		RowList->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 10.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
							.Text(Row.Title)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(8.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(STextBlock)
							.Visibility(bIsQueued ? EVisibility::Collapsed : EVisibility::Visible)
							.ColorAndOpacity(FStyleColors::Warning)
							.Text(LOCTEXT("PreviewNotQueued", "(not queued)"))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(12.0f, 2.0f, 0.0f, 0.0f)
					[
						SNew(SGridPanel)
						.FillColumn(1, 1.0f)
						+ SGridPanel::Slot(0, 0)
						.Padding(0.0f, 1.0f, 8.0f, 1.0f)
						[
							MakeLabel(LOCTEXT("PreviewPartsLabel", "Build parts:"))
						]
						+ SGridPanel::Slot(1, 0)
						.Padding(0.0f, 1.0f)
						[
							SNew(STextBlock)
							.AutoWrapText(true)
							.Text(Row.PartsText)
						]
						+ SGridPanel::Slot(0, 1)
						.Padding(0.0f, 1.0f, 8.0f, 1.0f)
						[
							MakeLabel(LOCTEXT("PreviewDestinationLabel", "Destination:"))
						]
						+ SGridPanel::Slot(1, 1)
						.Padding(0.0f, 1.0f)
						[
							SNew(STextBlock)
							.AutoWrapText(true)
							.Text(Row.DestinationText)
						]
						+ SGridPanel::Slot(0, 2)
						.Padding(0.0f, 1.0f, 8.0f, 1.0f)
						[
							MakeLabel(LOCTEXT("PreviewSizeLabel", "Size:"))
						]
						+ SGridPanel::Slot(1, 2)
						.Padding(0.0f, 1.0f)
						[
							SNew(STextBlock)
							.Text(SizeText)
						]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Top)
				[
					RemoveButton
				]
			];
	}

	if (Rows.IsEmpty())
	{
		RowList->AddSlot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PreviewNothingToDownload", "The download queue is empty and none of the checked builds are available in the selected build groups."))
			];
	}

	SummaryText->SetText(FText::Format(LOCTEXT("PreviewSummary", "{0} {0}|plural(one=build,other=builds) will be downloaded ({1} queued):"), Rows.Num(), NumQueued));

	// Expected size against the free space of each destination volume
	SpaceBox->ClearChildren();
	if (Rows.Num() > NumOplogs)
	{
		FText SizeLine = FText::Format(LOCTEXT("PreviewExpectedSize", "Expected download size: {0}"), FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(TotalBytes)));
		if (NumSizePending > 0)
		{
			SizeLine = FText::Format(LOCTEXT("PreviewExpectedSizePending", "{0} (still calculating {1} {1}|plural(one=build,other=builds))"), SizeLine, NumSizePending);
		}
		else if (NumSizeUnknown > 0)
		{
			SizeLine = FText::Format(LOCTEXT("PreviewExpectedSizeUnknown", "{0} (size of {1} {1}|plural(one=build,other=builds) unknown)"), SizeLine, NumSizeUnknown);
		}
		SpaceBox->AddSlot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.Text(SizeLine)
			];

		for (const TPair<FString, FVolumeNeed>& Volume : VolumeNeeds)
		{
			const bool bShortage = Volume.Value.ExpectedBytes > Volume.Value.FreeBytes;
			const FText VolumeName = FText::FromString(Volume.Key);
			SpaceBox->AddSlot()
				.AutoHeight()
				.Padding(0.0f, 2.0f, 0.0f, 0.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SNew(SImage)
						.Visibility(bShortage ? EVisibility::Visible : EVisibility::Collapsed)
						.Image(FAppStyle::Get().GetBrush("Icons.WarningWithColor"))
						.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity(bShortage ? FStyleColors::Warning : FStyleColors::Foreground)
						.Text(bShortage
							? FText::Format(LOCTEXT("PreviewLowSpace", "Warning: only {1} free on {0}, less than the {2} to download. Downloads can reuse files already on disk, so the real requirement may be lower."), VolumeName, FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(Volume.Value.FreeBytes)), FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(Volume.Value.ExpectedBytes)))
							: FText::Format(LOCTEXT("PreviewEnoughSpace", "{1} free on {0}"), VolumeName, FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(Volume.Value.FreeBytes))))
					]
				];
		}
	}
	if (NumOplogs > 0)
	{
		SpaceBox->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 2.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("PreviewOplogSizeNote", "Cook snapshot sizes are not estimated since their storage is deduplicated."))
			];
	}
}

#undef LOCTEXT_NAMESPACE
