// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNasSHKBrowserPanel.h"

#include "Algo/Compare.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "NasSHKScanner.h"
#include "ShaderAuditSession.h"
#include "ShaderAuditTypes.h"
#include "ShaderAuditProgress.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NasSHKBrowser"

namespace
{
	using UE::ShaderAudit::EShaderAuditBuildSource;
	using UE::ShaderAudit::FShaderAuditBuildBackend;
	using UE::ShaderAudit::FShaderAuditRowLabel;

	const TCHAR* const AllBranchesOption = TEXT("(All)");

	FSlateColor GetLabelColor(const FShaderAuditRowLabel& Label)
	{
		if (Label.Color.IsSet())
		{
			return FSlateColor(Label.Color.GetValue());
		}
		return Label.bSubdued ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
	}

	TSharedRef<STextBlock> MakeLabelText(const FShaderAuditRowLabel& Label, int32 FontSize)
	{
		return SNew(STextBlock)
			.Text(Label.Text)
			.ToolTipText(Label.ToolTip)
			.ColorAndOpacity(GetLabelColor(Label))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", FontSize));
	}
}

// ============================================================================
// Row widget
// ============================================================================

class SNasBrowserRow : public SMultiColumnTableRow<TSharedPtr<FNasBrowserItem>>
{
public:
	SLATE_BEGIN_ARGS(SNasBrowserRow) {}
		SLATE_ARGUMENT(TSharedPtr<FNasBrowserItem>, Item)
		SLATE_ARGUMENT(TWeakPtr<FShaderAuditBuildBackend>, Backend)
		SLATE_EVENT(FSimpleDelegate, OnClearCache)
		SLATE_EVENT(FSimpleDelegate, OnLoad)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
	{
		Item = InArgs._Item;
		WeakBackend = InArgs._Backend;
		OnClearCache = InArgs._OnClearCache;
		OnLoad = InArgs._OnLoad;
		if (Item.IsValid() && Item->Group.IsValid())
		{
			GroupKey = Item->Group->GetGroupKey();
			FormatKey = Item->FormatKey;
		}
		SMultiColumnTableRow::Construct(SMultiColumnTableRow::FArguments().Padding(FMargin(4.f, 2.f)), OwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override
	{
		const TSharedPtr<FShaderAuditBuildBackend> Backend = WeakBackend.Pin();
		if (!Item.IsValid() || !Item->Group.IsValid() || !Backend.IsValid())
		{
			return SNullWidget::NullWidget;
		}

		const bool bIsHeader = Item->Type == FNasBrowserItem::EType::GroupHeader;
		const FNasBuildGroup& Group = *Item->Group;

		// ---- Branch column ----
		if (InColumnName == TEXT("Branch"))
		{
			return bIsHeader ? MakeLabelText(Backend->GetGroupBranchLabel(Group), 10) : SNullWidget::NullWidget;
		}

		// ---- CL column ----
		if (InColumnName == TEXT("CL"))
		{
			if (bIsHeader)
			{
				return SNew(STextBlock)
					.Text(FText::AsNumber(Group.CL))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10));
			}
			return SNullWidget::NullWidget;
		}

		// ---- Formats column ----
		if (InColumnName == TEXT("Formats"))
		{
			if (bIsHeader)
			{
				const FShaderAuditRowLabel Label = Backend->GetGroupFormatsLabel(Group);
				return SNew(STextBlock)
					.Text(Label.Text)
					.ToolTipText(Label.ToolTip)
					.ColorAndOpacity(GetLabelColor(Label));
			}
			if (const FSessionFileInventory* Inv = Item->GetInventory())
			{
				// FormatKey is "TargetType|FormatName|Source".
				FString DisplayFormatName = FNasBuildGroup::GetBaseFormatKey(Item->FormatKey);
				int32 PipeIdx;
				if (DisplayFormatName.FindChar(TEXT('|'), PipeIdx))
				{
					DisplayFormatName = DisplayFormatName.Mid(PipeIdx + 1);
				}

				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(20.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(DisplayFormatName))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.f, 0.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.Text_Lambda([GroupWeak = TWeakPtr<FNasBuildGroup>(Item->Group), FKey = FormatKey]() -> FText
						{
							auto LiveGroup = GroupWeak.Pin();
							const FSessionFileInventory* LiveInv = LiveGroup ? LiveGroup->Formats.Find(FKey) : nullptr;
							if (!LiveInv || LiveInv->SHKTotalBytes <= 0) { return FText::GetEmpty(); }

							const int32 SHKCount = LiveInv->SHKFiles.Num();
							const FString SHKSize = UE::ShaderAudit::Utils::FormatBytes(LiveInv->SHKTotalBytes);
							if (LiveInv->BytecodeTotalBytes > 0)
							{
								const FString BytecodeSize = UE::ShaderAudit::Utils::FormatBytes(LiveInv->BytecodeTotalBytes);
								return FText::FromString(FString::Printf(TEXT("%s shk (%d) + %s bytecode (%d)"),
									*SHKSize, SHKCount, *BytecodeSize, LiveInv->BytecodeFiles.Num()));
							}
							return FText::FromString(FString::Printf(TEXT("%s shk (%d)"), *SHKSize, SHKCount));
						})
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Visibility(Inv->SHKTotalBytes > 0 ? EVisibility::Visible : EVisibility::Collapsed)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(SCircularThrobber)
						.Radius(6.f)
						.NumPieces(4)
						.Period(0.75f)
						.Visibility_Lambda([BackendWeak = WeakBackend, GKey = GroupKey, FKey = FormatKey]() -> EVisibility
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							return (LiveBackend && LiveBackend->IsFormatPending(GKey, FKey)) ? EVisibility::Visible : EVisibility::Collapsed;
						})
					];
			}
			return SNullWidget::NullWidget;
		}

		// ---- Date column ----
		if (InColumnName == TEXT("Date"))
		{
			if (bIsHeader && Item->Group.IsValid())
			{
				// Group header: most recent date across all formats
				return SNew(STextBlock)
					.Text_Lambda([GroupWeak = TWeakPtr<FNasBuildGroup>(Item->Group)]() -> FText
					{
						auto Group = GroupWeak.Pin();
						if (!Group) { return FText::GetEmpty(); }
						FDateTime Best;
						for (const TPair<FString, FSessionFileInventory>& Pair : Group->Formats)
						{
							const FDateTime T = Pair.Value.GetMostRecentTime();
							if (T > Best) { Best = T; }
						}
						if (Best == FDateTime()) { return FText::GetEmpty(); }
						return FText::AsDate(Best);
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10));
			}
			else if (const FSessionFileInventory* Inv = Item->GetInventory())
			{
				return SNew(STextBlock)
					.Text_Lambda([GroupWeak = TWeakPtr<FNasBuildGroup>(Item->Group), FKey = FormatKey]() -> FText
					{
						auto Group = GroupWeak.Pin();
						const FSessionFileInventory* LiveInv = Group ? Group->Formats.Find(FKey) : nullptr;
						if (!LiveInv) { return FText::GetEmpty(); }
						const FDateTime T = LiveInv->GetMostRecentTime();
						if (T == FDateTime()) { return FText::GetEmpty(); }
						return FText::AsDate(T);
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground());
			}
			return SNullWidget::NullWidget;
		}

		// ---- Status column ----
		if (InColumnName == TEXT("Status"))
		{
			const bool bCanClear = Backend->SupportsClearCache();
			if (bIsHeader)
			{
				const bool bHasCached = bCanClear && Group.GetNumCachedFormats() > 0;
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						// Read once: every backend change rebuilds the rows.
						MakeLabelText(Backend->GetGroupStatusLabel(Group), 9)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(FCoreStyle::Get(), "NoBorder")
						.ContentPadding(0)
						.Visibility(bHasCached ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("ClearCLTip", "Remove cached files for this CL"))
						.IsEnabled_Lambda([BackendWeak = WeakBackend]()
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							return LiveBackend && LiveBackend->CanClearCache();
						})
						.OnClicked_Lambda([this]() -> FReply
						{
							OnClearCache.ExecuteIfBound();
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ClearCLBtn", "X"))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
							.ColorAndOpacity(FLinearColor(0.8f, 0.2f, 0.2f))
						]
					];
			}
			if (Item->GetInventory())
			{
				const bool bEntryCached = bCanClear && Item->IsCached();
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
						.Text_Lambda([BackendWeak = WeakBackend, GKey = GroupKey, FKey = FormatKey]()
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							if (!LiveBackend)
							{
								return LOCTEXT("LoadEntryBtn", "Load");
							}
							if (LiveBackend->IsFormatQueued(GKey, FKey))
							{
								return LOCTEXT("CancelQueuedLoadEntryBtn", "Cancel queued");
							}
							return LiveBackend->IsFormatLoading(GKey, FKey)
								? (LiveBackend->CanCancelFormat(GKey, FKey) ? LOCTEXT("CancelLoadEntryBtn", "Cancel") : LOCTEXT("CancelingLoadEntryBtn", "Canceling"))
								: (FNasBuildGroup::IsFormatCached(FKey) ? LOCTEXT("LoadEntryBtn", "Load") : LOCTEXT("CacheEntryBtn", "Cache"));
						})
						.IsEnabled_Lambda([BackendWeak = WeakBackend, GKey = GroupKey, FKey = FormatKey]()
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							return LiveBackend && (LiveBackend->CanCancelFormat(GKey, FKey) || LiveBackend->CanLoadFormat(GKey, FKey));
						})
						.OnClicked_Lambda([this, BackendWeak = WeakBackend, GKey = GroupKey, FKey = FormatKey]() -> FReply
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							if (LiveBackend && (LiveBackend->IsFormatLoading(GKey, FKey) || LiveBackend->IsFormatQueued(GKey, FKey)))
							{
								LiveBackend->CancelFormat(GKey, FKey);
							}
							else
							{
								OnLoad.ExecuteIfBound();
							}
							return FReply::Handled();
						})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(SBox)
						.WidthOverride(100.f)
						[
						SNew(SProgressBar)
						.Percent_Lambda([BackendWeak = WeakBackend, GKey = GroupKey, FKey = FormatKey]()
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							return LiveBackend ? LiveBackend->GetFormatProgress(GKey, FKey) : TOptional<float>();
						})
						.Visibility_Lambda([BackendWeak = WeakBackend, GKey = GroupKey, FKey = FormatKey]()
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							return LiveBackend && LiveBackend->IsFormatLoading(GKey, FKey) ? EVisibility::Visible : EVisibility::Collapsed;
						})
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.f, 0.f, 0.f, 0.f)
					[
						MakeLabelText(Backend->GetFormatStatusLabel(Group, FormatKey), 9)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(FCoreStyle::Get(), "NoBorder")
						.ContentPadding(0)
						.Visibility(bEntryCached ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(LOCTEXT("ClearEntryTip", "Remove this cached file"))
						.IsEnabled_Lambda([BackendWeak = WeakBackend]()
						{
							const TSharedPtr<FShaderAuditBuildBackend> LiveBackend = BackendWeak.Pin();
							return LiveBackend && LiveBackend->CanClearCache();
						})
						.OnClicked_Lambda([this]() -> FReply
						{
							OnClearCache.ExecuteIfBound();
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ClearEntryBtn", "X"))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
							.ColorAndOpacity(FLinearColor(0.8f, 0.2f, 0.2f))
						]
					];
			}
			return SNullWidget::NullWidget;
		}

		return SNullWidget::NullWidget;
	}

private:
	TSharedPtr<FNasBrowserItem> Item;
	TWeakPtr<FShaderAuditBuildBackend> WeakBackend;
	FSimpleDelegate OnClearCache;
	FSimpleDelegate OnLoad;
	FString GroupKey;
	FString FormatKey;
};

// ============================================================================
// SNasSHKBrowserPanel
// ============================================================================

SNasSHKBrowserPanel::~SNasSHKBrowserPanel()
{
	if (ActiveBackend.IsValid())
	{
		ActiveBackend->OnChanged().RemoveAll(this);
		ActiveBackend->OnSessionsLoaded().RemoveAll(this);
		ActiveBackend->Cancel();
	}
}

void SNasSHKBrowserPanel::Construct(const FArguments& InArgs)
{
	OnSessionsLoaded = InArgs._OnSessionsLoaded;

	const FString CurrentBranchName = FApp::GetBranchName();
	bHasProject = FPaths::IsProjectFilePathSet() && !FPaths::GetProjectFilePath().IsEmpty();

	// Header row for the list view
	TSharedPtr<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		+ SHeaderRow::Column(TEXT("Branch"))
			.DefaultLabel(LOCTEXT("ColBranch", "Branch"))
			.FillWidth(0.15f)
		+ SHeaderRow::Column(TEXT("CL"))
			.DefaultLabel(LOCTEXT("ColCL", "CL"))
			.FillWidth(0.07f)
		+ SHeaderRow::Column(TEXT("Date"))
			.DefaultLabel(LOCTEXT("ColDate", "Date"))
			.FillWidth(0.07f)
		+ SHeaderRow::Column(TEXT("Formats"))
			.DefaultLabel(LOCTEXT("ColFormats", "Formats"))
			.FillWidth(0.51f)
		+ SHeaderRow::Column(TEXT("Status"))
			.DefaultLabel(LOCTEXT("ColStatus", "Status"))
			.FillWidth(0.20f);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(12.f, 8.f, 12.f, 2.f)
		[
			SNew(STextBlock)
			.Text(FText::Format(
				LOCTEXT("BranchHeader", "Branch: {0}   Project: {1}"),
				FText::FromString(CurrentBranchName.IsEmpty() ? TEXT("(unknown)") : CurrentBranchName),
				FText::FromString(!bHasProject ? TEXT("(unknown)") : FPaths::GetBaseFilename(FPaths::GetProjectFilePath()))))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(12.f, 0.f, 12.f, 4.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SourceLabel", "Source:"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SButton)
				.Text_Lambda([this]()
				{
					return IsActiveSource(EShaderAuditBuildSource::NAS) ? LOCTEXT("NasSelected", "NAS (selected)") : LOCTEXT("NasSource", "NAS");
				})
				.IsEnabled_Lambda([this]()
				{
					return !IsModalOperationActive();
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					bUserSelectedNas = true;
					SetActiveSource(EShaderAuditBuildSource::NAS);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Visibility_Lambda([this]()
				{
					return AvailableSources.Contains(EShaderAuditBuildSource::Zen) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.Text_Lambda([this]()
				{
					return IsActiveSource(EShaderAuditBuildSource::Zen) ? LOCTEXT("ZenSelected", "Zen (selected)") : LOCTEXT("ZenSource", "Zen");
				})
				.IsEnabled_Lambda([this]()
				{
					return !IsModalOperationActive();
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					bUserSelectedNas = false;
					SetActiveSource(EShaderAuditBuildSource::Zen);
					return FReply::Handled();
				})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(12.f, 0.f, 12.f, 0.f)
		[
			SAssignNew(SettingsBox, SBox)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f)
		[
			SNew(SSeparator)
		]

		// --- Branch filter + buttons ---
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(12.f, 6.f, 12.f, 4.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BranchLabel", "Branch:"))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SAssignNew(BranchCombo, SComboBox<TSharedPtr<FString>>)
				.OptionsSource(&BranchOptions)
				.OnSelectionChanged(this, &SNasSHKBrowserPanel::OnBranchSelected)
				.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item)
				{
					return SNew(STextBlock).Text(FText::FromString(Item.IsValid() ? *Item : TEXT("")));
				})
				.Content()
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return FText::FromString(SelectedBranch.IsValid() ? *SelectedBranch : TEXT("(None)"));
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("RefreshBtn", "Refresh"))
				.IsEnabled_Lambda([this]()
				{
					return !IsModalOperationActive();
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					RefreshActiveSource();
					return FReply::Handled();
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("ClearAllBtn", "Clear Cache"))
				.ToolTipText(LOCTEXT("ClearAllTip", "Delete all locally cached SHK files"))
				.IsEnabled_Lambda([this]()
				{
					return ActiveBackend.IsValid() && ActiveBackend->CanClearCache();
				})
				.Visibility_Lambda([this]()
				{
					return ActiveBackend.IsValid() && ActiveBackend->SupportsClearCache() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					KeepNasSelected();
					if (ActiveBackend.IsValid())
					{
						ActiveBackend->ClearCache(FString(), FString());
					}
					return FReply::Handled();
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("BrowseBtn", "Browse..."))
				.ToolTipText(LOCTEXT("BrowseTip", "Browse for local SHK files manually"))
				.IsEnabled_Lambda([this]()
				{
					return !IsModalOperationActive();
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					OnBrowseLocal();
					return FReply::Handled();
				})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f)
		[
			SNew(SSeparator)
		]

		// --- List view ---
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		.Padding(4.f)
		[
			SAssignNew(ListView, SListView<TSharedPtr<FNasBrowserItem>>)
			.ListItemsSource(&DisplayItems)
			.OnGenerateRow(this, &SNasSHKBrowserPanel::OnGenerateRow)
			.OnSelectionChanged_Lambda([this](TSharedPtr<FNasBrowserItem> ClickedItem, ESelectInfo::Type)
			{
				if (ClickedItem.IsValid())
				{
					if (ClickedItem->Type == FNasBrowserItem::EType::GroupHeader && ClickedItem->Group.IsValid())
					{
						const FString GroupKey = ClickedItem->Group->GetGroupKey();
						ToggleGroupExpanded(GroupKey);
					}
				}
				// Clear selection so the same row can be clicked again
				if (ListView.IsValid())
				{
					ListView->ClearSelection();
				}
			})
			.SelectionMode(ESelectionMode::Single)
			.HeaderRow(HeaderRow.ToSharedRef())
		]

		// --- Progress / status ---
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(12.f, 4.f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return ActiveBackend.IsValid() ? ActiveBackend->GetStatusText() : FText::GetEmpty();
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.ButtonStyle(FCoreStyle::Get(), "NoBorder")
					.ContentPadding(FMargin(4.f, 2.f))
					.Visibility_Lambda([this]()
					{
						return ActiveBackend.IsValid() && ActiveBackend->IsBusy() ? EVisibility::Visible : EVisibility::Hidden;
					})
					.OnClicked_Lambda([this]() -> FReply
					{
						KeepNasSelected();
						if (ActiveBackend.IsValid())
						{
							ActiveBackend->Cancel();
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("CancelScanBtn", "Cancel"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FLinearColor(0.8f, 0.2f, 0.2f))
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SNew(SProgressBar)
				.Percent_Lambda([this]()
				{
					return ActiveBackend.IsValid() ? ActiveBackend->GetProgress() : TOptional<float>();
				})
				// Hidden keeps the layout fixed: collapsing would resize the list.
				.Visibility_Lambda([this]()
				{
					return ActiveBackend.IsValid() && ActiveBackend->HasWorkInFlight() ? EVisibility::Visible : EVisibility::Hidden;
				})
			]
		]
	];

	// SharedThis is unsafe during Construct, so start the first source on the next tick.
	RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateLambda([this](double /*InCurrentTime*/, float /*InDeltaTime*/) -> EActiveTimerReturnType
	{
		SetActiveSource(EShaderAuditBuildSource::NAS);
		QuerySourceAvailability();
		return EActiveTimerReturnType::Stop;
	}));
}

// ============================================================================
// Source selection
// ============================================================================

bool SNasSHKBrowserPanel::IsModalOperationActive() const
{
	return (ActiveBackend && ActiveBackend->IsCacheOperationInProgress()) || FScopedProgressTask::IsAnyActive();
}

void SNasSHKBrowserPanel::SetActiveSource(EShaderAuditBuildSource Source)
{
	if (IsModalOperationActive())
	{
		return;
	}
	if (IsActiveSource(Source) || (Source != EShaderAuditBuildSource::NAS && !AvailableSources.Contains(Source)))
	{
		return;
	}

	if (ActiveBackend.IsValid())
	{
		ActiveBackend->OnChanged().RemoveAll(this);
		ActiveBackend->OnSessionsLoaded().RemoveAll(this);
		ActiveBackend->Cancel();
	}

	ActiveBackend = UE::ShaderAudit::MakeBuildBackend(Source);
	ActiveBackend->OnChanged().AddSP(this, &SNasSHKBrowserPanel::OnBackendChanged);
	ActiveBackend->OnSessionsLoaded().AddSP(this, &SNasSHKBrowserPanel::OnBackendSessionsLoaded);
	if (SettingsBox.IsValid())
	{
		const TSharedPtr<SWidget> Settings = ActiveBackend->MakeSettingsWidget();
		SettingsBox->SetContent(Settings.IsValid() ? Settings.ToSharedRef() : SNullWidget::NullWidget);
	}

	SelectedBranch.Reset();
	ActiveBackend->Start();
	OnBackendChanged();
}

void SNasSHKBrowserPanel::QuerySourceAvailability()
{
	if (!bHasProject)
	{
		return;
	}
	const TWeakPtr<SNasSHKBrowserPanel> WeakThis = SharedThis(this);
	UE::ShaderAudit::QueryBuildSourceAvailability(EShaderAuditBuildSource::Zen, [WeakThis](bool bAvailable)
	{
		const TSharedPtr<SNasSHKBrowserPanel> This = WeakThis.Pin();
		if (!This.IsValid())
		{
			return;
		}
		if (!bAvailable)
		{
			This->AvailableSources.Remove(EShaderAuditBuildSource::Zen);
			return;
		}
		This->AvailableSources.Add(EShaderAuditBuildSource::Zen);
		// Focus inside the panel means the user is working with NAS, e.g. typing a cache directory.
		if (!This->bUserSelectedNas && !This->HasFocusedDescendants())
		{
			This->SetActiveSource(EShaderAuditBuildSource::Zen);
		}
	});
}

void SNasSHKBrowserPanel::KeepNasSelected()
{
	bUserSelectedNas |= IsActiveSource(EShaderAuditBuildSource::NAS);
}

void SNasSHKBrowserPanel::RefreshActiveSource()
{
	if (IsModalOperationActive())
	{
		return;
	}
	KeepNasSelected();
	if (ActiveBackend.IsValid())
	{
		ActiveBackend->Reset();
		ActiveBackend->Refresh();
	}
	if (!AvailableSources.Contains(EShaderAuditBuildSource::Zen))
	{
		QuerySourceAvailability();
	}
}

void SNasSHKBrowserPanel::OnBackendChanged()
{
	UpdateBranchList();
	RebuildFilteredItems();
}

void SNasSHKBrowserPanel::OnBackendSessionsLoaded()
{
	OnSessionsLoaded.ExecuteIfBound();
}

// ============================================================================
// Branch filter and rows
// ============================================================================

void SNasSHKBrowserPanel::UpdateBranchList()
{
	const TSharedPtr<FString> PreviousSelection = SelectedBranch;
	const FString PreviousBranch = SelectedBranch.IsValid() ? *SelectedBranch : FString();
	SelectedBranch.Reset();
	if (!ActiveBackend.IsValid())
	{
		BranchOptions.Empty();
		return;
	}

	const bool bCanShowAll = ActiveBackend->CanShowAllBranches();
	TArray<FString> NewOptions;
	if (bCanShowAll)
	{
		NewOptions.Add(AllBranchesOption);
	}
	NewOptions.Append(ActiveBackend->GetBranchOptions());

	// The NAS scan broadcasts every 0.5 s; replacing unchanged options would reset an open dropdown.
	const bool bOptionsChanged = !Algo::Compare(NewOptions, BranchOptions, [](const FString& NewOption, const TSharedPtr<FString>& Option)
	{
		return NewOption == *Option;
	});
	if (bOptionsChanged)
	{
		BranchOptions.Reset(NewOptions.Num());
		for (FString& Option : NewOptions)
		{
			BranchOptions.Add(MakeShared<FString>(MoveTemp(Option)));
		}
	}

	const FString DefaultBranch = ActiveBackend->GetDefaultBranch();
	auto FindOption = [this](const FString& Value) -> TSharedPtr<FString>
	{
		const TSharedPtr<FString>* Found = BranchOptions.FindByPredicate([&Value](const TSharedPtr<FString>& Option)
		{
			return *Option == Value;
		});
		return Found ? *Found : TSharedPtr<FString>();
	};
	// A backend that lists one branch at a time owns the selection; otherwise keep the user's filter.
	SelectedBranch = bCanShowAll ? FindOption(PreviousBranch) : FindOption(DefaultBranch);
	if (!SelectedBranch.IsValid() && bCanShowAll)
	{
		SelectedBranch = FindOption(DefaultBranch);
	}
	if (!SelectedBranch.IsValid() && !BranchOptions.IsEmpty())
	{
		SelectedBranch = BranchOptions[0];
	}

	if (BranchCombo.IsValid() && (bOptionsChanged || SelectedBranch != PreviousSelection))
	{
		TGuardValue<bool> Guard(bUpdatingBranchList, true);
		if (bOptionsChanged)
		{
			BranchCombo->RefreshOptions();
		}
		BranchCombo->SetSelectedItem(SelectedBranch);
	}
}

void SNasSHKBrowserPanel::OnBranchSelected(TSharedPtr<FString> Item, ESelectInfo::Type /*SelectInfo*/)
{
	if (bUpdatingBranchList || !Item.IsValid() || !ActiveBackend.IsValid())
	{
		return;
	}
	KeepNasSelected();
	SelectedBranch = Item;
	if (!ActiveBackend->CanShowAllBranches())
	{
		ActiveBackend->SelectBranch(*Item);
	}
	RebuildFilteredItems();
}

void SNasSHKBrowserPanel::RebuildFilteredItems()
{
	DisplayItems.Empty();
	if (ActiveBackend.IsValid())
	{
		const bool bFilterBranch = SelectedBranch.IsValid() && *SelectedBranch != AllBranchesOption;
		const TSet<FString>& ExpandedGroups = ActiveBackend->GetExpandedGroups();

		TArray<TSharedPtr<FNasBuildGroup>> SortedGroups;
		ActiveBackend->GetGroups().GenerateValueArray(SortedGroups);
		SortedGroups.Sort([](const TSharedPtr<FNasBuildGroup>& A, const TSharedPtr<FNasBuildGroup>& B)
		{
			return A->CL > B->CL;
		});

		for (const TSharedPtr<FNasBuildGroup>& GroupPtr : SortedGroups)
		{
			if (bFilterBranch && !ActiveBackend->IsGroupInBranch(*GroupPtr, *SelectedBranch))
			{
				continue;
			}
			DisplayItems.Add(FNasBrowserItem::MakeGroupHeader(GroupPtr));
			if (!ExpandedGroups.Contains(GroupPtr->GetGroupKey()))
			{
				continue;
			}

			// One row per base format (TargetType|FormatName), preferring complete Local rows over remote ones, in alphabetical order.
			TArray<TPair<FString, FString>> SortedFormats;
			for (const TPair<FString, FString>& BestPair : GroupPtr->ResolveBestFormats(ActiveBackend->ShouldIncludeBytecode()))
			{
				SortedFormats.Emplace(BestPair.Key, BestPair.Value);
			}
			SortedFormats.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B)
			{
				return A.Key < B.Key;
			});
			for (const TPair<FString, FString>& SortedPair : SortedFormats)
			{
				DisplayItems.Add(FNasBrowserItem::MakeFormatEntry(GroupPtr, SortedPair.Value));
			}
		}
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

// ============================================================================
// Expand / collapse
// ============================================================================

void SNasSHKBrowserPanel::ToggleGroupExpanded(const FString& GroupKey)
{
	if (!ActiveBackend.IsValid())
	{
		return;
	}
	KeepNasSelected();
	TSet<FString>& SourceExpandedGroups = ActiveBackend->GetExpandedGroups();
	if (SourceExpandedGroups.Contains(GroupKey))
	{
		SourceExpandedGroups.Remove(GroupKey);
	}
	else
	{
		SourceExpandedGroups.Add(GroupKey);
	}
	RebuildFilteredItems();

	if (SourceExpandedGroups.Contains(GroupKey))
	{
		ActiveBackend->OnGroupExpanded(GroupKey);
	}
}

// ============================================================================
// UI callbacks
// ============================================================================

TSharedRef<ITableRow> SNasSHKBrowserPanel::OnGenerateRow(
	TSharedPtr<FNasBrowserItem> Item,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	FSimpleDelegate ClearDelegate;
	FSimpleDelegate LoadDelegate;
	if (Item.IsValid() && Item->Group.IsValid() && ActiveBackend.IsValid())
	{
		const FString GroupKey = Item->Group->GetGroupKey();
		const FString FormatKey = Item->Type == FNasBrowserItem::EType::FormatEntry ? Item->FormatKey : FString();
		const TWeakPtr<FShaderAuditBuildBackend> WeakBackend = ActiveBackend;
		const TWeakPtr<SNasSHKBrowserPanel> WeakPanel = SharedThis(this);
		ClearDelegate = FSimpleDelegate::CreateLambda([WeakBackend, WeakPanel, GroupKey, FormatKey]()
		{
			if (const TSharedPtr<SNasSHKBrowserPanel> Panel = WeakPanel.Pin())
			{
				Panel->KeepNasSelected();
			}
			if (const TSharedPtr<FShaderAuditBuildBackend> Backend = WeakBackend.Pin())
			{
				Backend->ClearCache(GroupKey, FormatKey);
			}
		});
		if (Item->Type == FNasBrowserItem::EType::FormatEntry)
		{
			LoadDelegate = FSimpleDelegate::CreateLambda([WeakBackend, WeakPanel, GroupKey, FormatKey]()
			{
				if (const TSharedPtr<SNasSHKBrowserPanel> Panel = WeakPanel.Pin())
				{
					Panel->KeepNasSelected();
				}
				if (const TSharedPtr<FShaderAuditBuildBackend> Backend = WeakBackend.Pin())
				{
					Backend->Load(GroupKey, FormatKey);
				}
			});
		}
	}

	return SNew(SNasBrowserRow, OwnerTable)
		.Item(Item)
		.Backend(ActiveBackend)
		.OnClearCache(ClearDelegate)
		.OnLoad(LoadDelegate);
}

void SNasSHKBrowserPanel::OnBrowseLocal()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return;
	}

	const void* ParentHandle = nullptr;

	TArray<FString> OutFiles;
	DesktopPlatform->OpenFileDialog(
		ParentHandle,
		TEXT("Select SHK File"),
		TEXT(""),
		TEXT(""),
		TEXT("SHK Files (*.shk)|*.shk"),
		EFileDialogFlags::Multiple,
		OutFiles);

	if (OutFiles.Num() > 0)
	{
		const TSharedRef<SNasSHKBrowserPanel> KeepAlive = SharedThis(this);
		if (IsModalOperationActive())
		{
			return;
		}
		// Expand to include all SHK siblings (same session name)
		TArray<FString> AllSiblings = FSessionFileInventory::FindSHKSiblings(OutFiles[0], /*bShowProgress=*/ true);
		FSessionFileInventory Inventory = FSessionFileInventory::Gather(AllSiblings);
		TArray<TSharedPtr<FShaderAuditSession>> NewSessions = FShaderAuditSession::LoadFromInventory(Inventory);
		FShaderAuditSession::GetSessions().Append(NewSessions);
		OnSessionsLoaded.ExecuteIfBound();
	}
}

#undef LOCTEXT_NAMESPACE
