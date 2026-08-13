// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Pickers/AssetPicker/STedsAssetPickerView.h"

#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "Widgets/Pickers/TedsPickerConfig.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Widgets/STedsTableViewer.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Views/ITypedTableView.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STedsAssetPickerView"

namespace UE::Editor::AssetData
{
	using namespace UE::Editor::DataStorage;

	void STedsAssetPickerView::Construct(const FArguments& InArgs)
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
		if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS asset picker widget before TEDS is initialized")))
		{
			ChildSlot
				[
					SNew(STextBlock)
						.Text(LOCTEXT("TedsAssetPickerErrorText", "No valid editor data storage available."))
				];
			return;
		}

		OnSelectionChanged = InArgs._OnSelectionChanged;
		OnExtendViewOptionsMenu = InArgs._OnExtendViewOptionsMenu;
		bGenerateRowToolTips = InArgs._GenerateRowToolTips;
		const bool bSearchingEnabled = !InArgs._AutohideSearchBar;

		SaveSettingsName = InArgs._SaveSettingsName;
		if (!SaveSettingsName.IsNone())
		{
			UTedsPickerConfig::Initialize();
		}

		TSharedPtr<QueryStack::IRowNode> RowSource = InArgs._RowSource;
		if (!ensureMsgf(RowSource, TEXT("STedsAssetPickerView requires a RowSource supplying the asset rows to list")))
		{
			RowSource = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
		}

		// For now, search over the asset rows' Content Browser virtual path (path + asset name).
		// Extend to the full CB search capabilities later.
		TSharedPtr<QueryStack::IRowNode> ViewerRowsNode = RowSource;
		if (bSearchingEnabled)
		{
			SearchFilterNode = MakeSearchFilterNode(RowSource.ToSharedRef());
			ViewerRowsNode = SearchFilterNode;
		}

		const TSharedRef<SWidget> TableViewerWidget = MakeTableViewer(ViewerRowsNode);
		RestoreThumbnailSize();
		InitializeTooltipExpansion(InArgs._ExpandToolTipsByDefault);

		ChildSlot
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 4.0f)
				[
					MakeToolbar(bSearchingEnabled)
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					TableViewerWidget
				]
			];
	}

	//~ Widget construction

	TSharedRef<SWidget> STedsAssetPickerView::MakeTableViewer(const TSharedPtr<QueryStack::IRowNode>& InViewerRowsNode)
	{
		const IUiProvider::FPurposeID CellWidgetPurpose =
			IUiProvider::FPurposeInfo("ContentBrowser", "RowLabel", NAME_None).GeneratePurposeID();

		SAssignNew(TableViewer, STedsTableViewer)
			.QueryStack(InViewerRowsNode)
			.Columns({ FAssetNameColumn::StaticStruct(), FAssetTag::StaticStruct(), FAssetClassColumn::StaticStruct() })
			.CellWidgetPurpose(CellWidgetPurpose)
			.GenerateRowToolTip(bGenerateRowToolTips)
			.OnSelectionChanged(STedsTableViewer::FOnSelectionChanged::CreateSP(
				this, &STedsAssetPickerView::OnTableViewerSelectionChanged));

		return TableViewer.ToSharedRef();
	}

	TSharedRef<SWidget> STedsAssetPickerView::MakeToolbar(bool bSearchingEnabled)
	{
		TSharedRef<SWidget> SearchWidget = SNullWidget::NullWidget;
		if (bSearchingEnabled)
		{
			SearchWidget = SNew(SSearchBox)
				.OnTextChanged(this, &STedsAssetPickerView::OnSearchTextChanged)
				.DelayChangeNotificationsWhileTyping(false);
		}

		// Search bar on the same row as the View Options gear.
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SearchWidget
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				.HasDownArrow(false)
				.OnGetMenuContent(this, &STedsAssetPickerView::MakeViewOptionsMenu)
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];
	}

	//~ View Options menu

	TSharedRef<SWidget> STedsAssetPickerView::MakeViewOptionsMenu()
	{
		FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/false, nullptr);
		AddThumbnailSizeSection(MenuBuilder);
		AddTooltipExpansionSection(MenuBuilder);
		ExtendViewOptionsMenu(MenuBuilder);
		return MenuBuilder.MakeWidget();
	}

	void STedsAssetPickerView::ExtendViewOptionsMenu(FMenuBuilder& MenuBuilder)
	{
		OnExtendViewOptionsMenu.ExecuteIfBound(MenuBuilder);
	}

	void STedsAssetPickerView::AddThumbnailSizeSection(FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("ThumbnailSizeSection", "Thumbnail Size"));
		for (int32 EnumValue = static_cast<int32>(EThumbnailSize::Tiny); EnumValue < static_cast<int32>(EThumbnailSize::MAX); ++EnumValue)
		{
			const EThumbnailSize Size = static_cast<EThumbnailSize>(EnumValue);
			MenuBuilder.AddMenuEntry(
				TedsAssetDataHelper::ThumbnailSizeToDisplayName(Size),
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &STedsAssetPickerView::SetThumbnailSize, Size),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &STedsAssetPickerView::IsThumbnailSizeChecked, Size)),
				NAME_None,
				EUserInterfaceActionType::RadioButton);
		}
		MenuBuilder.EndSection();
	}

	void STedsAssetPickerView::AddTooltipExpansionSection(FMenuBuilder& MenuBuilder)
	{
		if (!bGenerateRowToolTips)
		{
			return;
		}

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("AssetDetailsSection", "Asset Details"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("AlwaysExpandTooltips", "Always Expand Tooltips"),
			LOCTEXT("AlwaysExpandTooltipsToolTip", "Toggle asset tooltip expansion default state"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &STedsAssetPickerView::ToggleExpandToolTips),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &STedsAssetPickerView::AreToolTipsExpanded)),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);
		MenuBuilder.EndSection();
	}

	//~ Thumbnail size

	void STedsAssetPickerView::RestoreThumbnailSize()
	{
		// Thumbnail size is driven by columns on the table-viewer widget row.
		if (!SaveSettingsName.IsNone())
		{
			CurrentThumbnailSize = UTedsPickerConfig::Get()->GetInstanceConfig(SaveSettingsName).View.GetThumbnailSize();
		}
		const RowHandle ViewerRow = TableViewer->GetWidgetRowHandle();
		if (Storage->IsRowAvailable(ViewerRow))
		{
			Storage->AddColumn(ViewerRow, FThumbnailSizeColumn_Experimental{ .ThumbnailSize = CurrentThumbnailSize });
			Storage->AddColumn(ViewerRow, FSizeValueColumn_Experimental{ .SizeValue = TedsAssetDataHelper::ThumbnailSizeToBoxSize(CurrentThumbnailSize, ETableViewMode::List) });
			Storage->AddColumn(ViewerRow, FWidgetPaddingColumn_Experimental{ .Padding = TedsAssetDataHelper::ThumbnailSizeToPadding(CurrentThumbnailSize) });
			Storage->AddColumn(ViewerRow, FThumbnailEditModeColumn_Experimental{ .IsEditModeToggled = false });
		}
	}

	void STedsAssetPickerView::SetThumbnailSize(EThumbnailSize NewSize)
	{
		CurrentThumbnailSize = NewSize;

		// Persist the size for this picker instance so it survives recreation.
		if (!SaveSettingsName.IsNone())
		{
			UTedsPickerConfig::Get()->SetThumbnailSize(SaveSettingsName, NewSize);
		}

		// Mutate the existing columns in place; the thumbnail cell widgets read these each layout, so the viewer picks up the new size without being rebuilt.
		const RowHandle ViewerRow = TableViewer->GetWidgetRowHandle();
		if (Storage->IsRowAvailable(ViewerRow))
		{
			if (FThumbnailSizeColumn_Experimental* ThumbnailSizeColumn = Storage->GetColumn<FThumbnailSizeColumn_Experimental>(ViewerRow))
			{
				ThumbnailSizeColumn->ThumbnailSize = NewSize;
			}
			if (FSizeValueColumn_Experimental* SizeValueColumn = Storage->GetColumn<FSizeValueColumn_Experimental>(ViewerRow))
			{
				SizeValueColumn->SizeValue = TedsAssetDataHelper::ThumbnailSizeToBoxSize(NewSize, ETableViewMode::List);
			}
			if (FWidgetPaddingColumn_Experimental* PaddingColumn = Storage->GetColumn<FWidgetPaddingColumn_Experimental>(ViewerRow))
			{
				PaddingColumn->Padding = TedsAssetDataHelper::ThumbnailSizeToPadding(NewSize);
			}
		}
	}

	bool STedsAssetPickerView::IsThumbnailSizeChecked(EThumbnailSize Size) const
	{
		return CurrentThumbnailSize == Size;
	}

	//~ Tooltip expansion

	void STedsAssetPickerView::InitializeTooltipExpansion(bool bExpandToolTips)
	{
		if (!SaveSettingsName.IsNone())
		{
			bExpandToolTips = UTedsPickerConfig::Get()->GetInstanceConfig(SaveSettingsName).View.GetExpandToolTips(bExpandToolTips);
		}
		const RowHandle ViewerRow = TableViewer->GetWidgetRowHandle();
		if (!bExpandToolTips && Storage->IsRowAvailable(ViewerRow))
		{
			Storage->AddColumn<FCollapsedRowToolTipsTag>(ViewerRow);
		}
	}

	void STedsAssetPickerView::ToggleExpandToolTips()
	{
		// Flip the tag; the row tooltips re-resolve it on their next opening.
		const RowHandle ViewerRow = TableViewer->GetWidgetRowHandle();
		if (!Storage->IsRowAvailable(ViewerRow))
		{
			return;
		}

		// A currently collapsed row flips to expanded, and vice versa.
		const bool bNewExpandToolTips = Storage->HasColumns<FCollapsedRowToolTipsTag>(ViewerRow);
		if (bNewExpandToolTips)
		{
			Storage->RemoveColumn<FCollapsedRowToolTipsTag>(ViewerRow);
		}
		else
		{
			Storage->AddColumn<FCollapsedRowToolTipsTag>(ViewerRow);
		}

		// Persist the state for this picker instance.
		if (!SaveSettingsName.IsNone())
		{
			UTedsPickerConfig::Get()->SetExpandToolTips(SaveSettingsName, bNewExpandToolTips);
		}
	}

	bool STedsAssetPickerView::AreToolTipsExpanded() const
	{
		// Mirrors SRowToolTip: an unavailable row reads as expanded.
		const RowHandle ViewerRow = TableViewer->GetWidgetRowHandle();
		return !Storage->IsRowAvailable(ViewerRow) || !Storage->HasColumns<FCollapsedRowToolTipsTag>(ViewerRow);
	}

	//~ Search

	TSharedRef<QueryStack::FRowFilterNode> STedsAssetPickerView::MakeSearchFilterNode(const TSharedRef<QueryStack::IRowNode>& InRowSource)
	{
		using namespace UE::Editor::DataStorage::Queries;

		return MakeShared<QueryStack::FRowFilterNode>(Storage, InRowSource,
			[Widget = AsWeak()](TConstQueryContext<CurrentRowInfo> Context, const FVirtualPathColumn_Experimental& VirtualPathColumn)
			{
				if (const TSharedPtr<SWidget> WidgetPtr = Widget.Pin())
				{
					return static_cast<const STedsAssetPickerView*>(WidgetPtr.Get())->MatchesSearchText(VirtualPathColumn);
				}
				return true;
			});
	}

	bool STedsAssetPickerView::MatchesSearchText(const FVirtualPathColumn_Experimental& VirtualPathColumn) const
	{
		if (SearchText.IsEmpty())
		{
			return true;
		}

		TArray<FString> SearchTokens;
		SearchText.ToString().ParseIntoArrayWS(SearchTokens);
		const FString VirtualPath = VirtualPathColumn.VirtualPath.ToString();

		for (const FString& SearchToken : SearchTokens)
		{
			if (!VirtualPath.Contains(SearchToken, ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		return true;
	}

	void STedsAssetPickerView::OnSearchTextChanged(const FText& InSearchText)
	{
		SearchText = InSearchText;
		if (SearchFilterNode)
		{
			SearchFilterNode->ForceRefresh();
		}
	}

	//~ Selection

	void STedsAssetPickerView::OnTableViewerSelectionChanged(RowHandle Row, ESelectInfo::Type SelectInfo)
	{
		OnSelectionChanged.ExecuteIfBound(Row, SelectInfo);
	}
} // namespace UE::Editor::AssetData

#undef LOCTEXT_NAMESPACE
