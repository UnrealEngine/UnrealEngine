// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Pickers/VerseTypePicker/SVerseTypePickerContext.h"

#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "Widgets/Pickers/TedsPickerConfig.h"

#include "AssetThumbnail.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "TedsHierarchyNode.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackExecutor.h"
#include "TedsRelationNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowMergeNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Widgets/STedsTableViewer.h"

#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Views/ITypedTableView.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SVerseTypePickerContext"

namespace UE::Editor::AssetData
{
	using namespace UE::Editor::DataStorage;

	void SVerseTypePickerContext::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		bSelectAssetValues = InArgs._SelectAssetValues;
		Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
		if (Storage)
		{
			VerseTypeAssetRelation = Storage->FindRelationType(VerseTypeAssetRelationName);
		}
		// Type selection requires the relation; asset values already identify their backing row.
		if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS VerseAssetPicker context widget before TEDS is initialized"))
			|| (!bSelectAssetValues && !ensureMsgf(Storage->IsValidRelationType(VerseTypeAssetRelation),
				TEXT("Cannot create a TEDS VerseAssetPicker context widget before the '%s' relation type is registered"), *VerseTypeAssetRelationName.ToString())))
		{
			ChildSlot
				[
					SNew(STextBlock)
						.Text(LOCTEXT("VerseAssetPickerErrorText", "Unable to show Verse types. Check the Output Log for details."))
				];
			return;
		}

		OnSelectionChanged = InArgs._OnSelectionChanged;
		CurrentThumbnailSize = EThumbnailSize::Medium;
		bGenerateRowToolTips = InArgs._GenerateRowToolTips;
		const bool bSearchingEnabled = !InArgs._AutohideSearchBar;

		SaveSettingsName = InArgs._SaveSettingsName;
		if (!SaveSettingsName.IsNone())
		{
			UTedsPickerConfig::Initialize();
		}

		TSharedPtr<QueryStack::IRowNode> RowSource;
		if (bSelectAssetValues)
		{
			// Missing caller constraints must never expose every asset.
			RowSource = InArgs._BaseType ? InArgs._QueryStack : nullptr;
			if (!RowSource)
			{
				RowSource = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
			}
		}
		else
		{
			// Enumerate the Verse type rows; the redirect below follows each row's relation, so nothing needs selecting.
			{
				FQueryDescription Query =
					Select()
					.Where()
					.All<FVerseAssetTag>()
					.Compile();
				QueryNode = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(Query));
			}

			RowSource = MakeShared<QueryStack::FRowQueryResultsNode>(
				*Storage, QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

			TSharedPtr<QueryStack::IRowNode> CallerRowsNode = InArgs._QueryStack;
			if (!CallerRowsNode && InArgs._Query.IsSet())
			{
				const TSharedRef<QueryStack::FQueryNode> CallerQueryNode = MakeShared<QueryStack::FQueryNode>(*Storage, InArgs._Query.GetValue());
				if (CallerQueryNode->GetQuery() != InvalidQueryHandle)
				{
					CallerRowsNode = MakeShared<QueryStack::FRowQueryResultsNode>(
						*Storage, CallerQueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
				}
				else
				{
					// An invalid caller query must not broaden the available choices.
					CallerRowsNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
				}
			}
			if (CallerRowsNode)
			{
				// Make sure that only FVerseAssetTag are selected.
				TSharedPtr<QueryStack::IRowNode> MergeNodes[] = { RowSource, CallerRowsNode };
				RowSource = MakeShared<QueryStack::FRowMergeNode>(MergeNodes, QueryStack::FRowMergeNode::EMergeApproach::Repeating);
			}

			// Restrict to the BaseType subtree by intersecting with the class hierarchy.
			// Without a BaseType the picker intentionally shows an empty list.
			TSharedPtr<QueryStack::IRowNode> TypeRowsNode;
			if (InArgs._BaseType)
			{
				const RowHandle BaseClassRowHandle = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(InArgs._BaseType));
				const FHierarchyHandle ClassHierarchyHandle = Storage->FindHierarchyByName(TypeInfo::ClassHierarchyName);
				if (Storage->IsRowAvailable(BaseClassRowHandle)
					&& ensureMsgf(Storage->IsValidHierarchyHandle(ClassHierarchyHandle), TEXT("The class hierarchy '%s' is not registered; the Verse type picker falls back to an empty list"), *TypeInfo::ClassHierarchyName.ToString()))
				{
					FRowHandleArray BaseClassHandleArray;
					BaseClassHandleArray.Add(BaseClassRowHandle);
					TSharedPtr<QueryStack::IRowNode> BaseClassRowNode = MakeShared<QueryStack::FRowArrayNode>(BaseClassHandleArray);

					const QueryStack::FHierarchyRowNode::EFilterFlags FilterFlags = InArgs._ShowBaseType
						? QueryStack::FHierarchyRowNode::EFilterFlags::None
						: QueryStack::FHierarchyRowNode::EFilterFlags::OnlyIncludeChildRows;

					TSharedPtr<QueryStack::IRowNode> HierarchyNode = MakeShared<QueryStack::FHierarchyRowNode>(*Storage, ClassHierarchyHandle,
						BaseClassRowNode, QueryStack::FHierarchyRowNode::ESyncFlags::IncrementWhenDifferent, FilterFlags);

					// Do an initial update to populate the node.
					QueryStack::FExplicitUpdateExecutor(TEXT("SVerseTypePickerContext Query Stack one-shot"), HierarchyNode).Update();

					TSharedPtr<QueryStack::IRowNode> MergeNodes[] = { RowSource, HierarchyNode };
					TypeRowsNode = MakeShared<QueryStack::FRowMergeNode>(MergeNodes, QueryStack::FRowMergeNode::EMergeApproach::Repeating);
				}
			}
			if (!TypeRowsNode)
			{
				TypeRowsNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
			}

			// Types whose asset row hasn't been resolved yet are dropped;
			// resolving consumes a column on the type row, which refreshes RowSource and re-runs the redirect.
			RedirectNode = MakeShared<QueryStack::FRelationRowNode>(*Storage, TypeRowsNode, VerseTypeAssetRelation);

			RowSource = RedirectNode;
		}

		// The caller's asset filter; the delegate reports rows to filter out while the node keeps rows its filter accepts, hence the inversion.
		if (InArgs._OnShouldFilterAsset.IsBound())
		{
			RowSource = MakeShared<QueryStack::FRowFilterNode>(Storage, RowSource,
				[OnShouldFilterAsset = InArgs._OnShouldFilterAsset](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
				{
					return !OnShouldFilterAsset.Execute(Context.GetCurrentRow());
				});
		}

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

	TSharedRef<SWidget> SVerseTypePickerContext::MakeTableViewer(const TSharedPtr<QueryStack::IRowNode>& InViewerRowsNode)
	{
		const IUiProvider::FPurposeID CellWidgetPurpose =
			IUiProvider::FPurposeInfo("ContentBrowser", "RowLabel", NAME_None).GeneratePurposeID();

		SAssignNew(TableViewer, STedsTableViewer)
			.QueryStack(InViewerRowsNode)
			.Columns({ FAssetNameColumn::StaticStruct(), FAssetTag::StaticStruct(), FAssetClassColumn::StaticStruct() })
			.CellWidgetPurpose(CellWidgetPurpose)
			.GenerateRowToolTip(bGenerateRowToolTips)
			.OnSelectionChanged(STedsTableViewer::FOnSelectionChanged::CreateSP(
				this, &SVerseTypePickerContext::OnAssetPickerSelectionChanged));

		return TableViewer.ToSharedRef();
	}

	TSharedRef<SWidget> SVerseTypePickerContext::MakeToolbar(bool bSearchingEnabled)
	{
		TSharedRef<SWidget> SearchWidget = SNullWidget::NullWidget;
		if (bSearchingEnabled)
		{
			SearchWidget = SNew(SSearchBox)
				.OnTextChanged(this, &SVerseTypePickerContext::OnSearchTextChanged)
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
				.OnGetMenuContent(this, &SVerseTypePickerContext::MakeViewOptionsMenu)
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];
	}

	TSharedRef<SWidget> SVerseTypePickerContext::MakeViewOptionsMenu()
	{
		FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/false, nullptr);
		AddThumbnailSizeSection(MenuBuilder);
		AddTooltipExpansionSection(MenuBuilder);
		return MenuBuilder.MakeWidget();
	}

	void SVerseTypePickerContext::AddThumbnailSizeSection(FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.BeginSection(NAME_None, NSLOCTEXT("STedsAssetPickerView", "ThumbnailSizeSection", "Thumbnail Size"));
		for (int32 EnumValue = static_cast<int32>(EThumbnailSize::Tiny); EnumValue < static_cast<int32>(EThumbnailSize::MAX); ++EnumValue)
		{
			const EThumbnailSize Size = static_cast<EThumbnailSize>(EnumValue);
			MenuBuilder.AddMenuEntry(
				TedsAssetDataHelper::ThumbnailSizeToDisplayName(Size),
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SVerseTypePickerContext::SetThumbnailSize, Size),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SVerseTypePickerContext::IsThumbnailSizeChecked, Size)),
				NAME_None,
				EUserInterfaceActionType::RadioButton);
		}
		MenuBuilder.EndSection();
	}

	void SVerseTypePickerContext::AddTooltipExpansionSection(FMenuBuilder& MenuBuilder)
	{
		if (!bGenerateRowToolTips)
		{
			return;
		}

		MenuBuilder.BeginSection(NAME_None, NSLOCTEXT("STedsAssetPickerView", "AssetDetailsSection", "Asset Details"));
		MenuBuilder.AddMenuEntry(
			NSLOCTEXT("STedsAssetPickerView", "AlwaysExpandTooltips", "Always Expand Tooltips"),
			NSLOCTEXT("STedsAssetPickerView", "AlwaysExpandTooltipsToolTip", "Toggle asset tooltip expansion default state"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SVerseTypePickerContext::ToggleExpandToolTips),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SVerseTypePickerContext::AreToolTipsExpanded)),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);
		MenuBuilder.EndSection();
	}

	void SVerseTypePickerContext::RestoreThumbnailSize()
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

	void SVerseTypePickerContext::SetThumbnailSize(EThumbnailSize NewSize)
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

	bool SVerseTypePickerContext::IsThumbnailSizeChecked(EThumbnailSize Size) const
	{
		return CurrentThumbnailSize == Size;
	}

	void SVerseTypePickerContext::InitializeTooltipExpansion(bool bExpandToolTips)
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

	void SVerseTypePickerContext::ToggleExpandToolTips()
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

	bool SVerseTypePickerContext::AreToolTipsExpanded() const
	{
		// Mirrors SRowToolTip: an unavailable row reads as expanded.
		const RowHandle ViewerRow = TableViewer->GetWidgetRowHandle();
		return !Storage->IsRowAvailable(ViewerRow) || !Storage->HasColumns<FCollapsedRowToolTipsTag>(ViewerRow);
	}

	TSharedRef<QueryStack::FRowFilterNode> SVerseTypePickerContext::MakeSearchFilterNode(const TSharedRef<QueryStack::IRowNode>& InRowSource)
	{
		using namespace UE::Editor::DataStorage::Queries;

		return MakeShared<QueryStack::FRowFilterNode>(Storage, InRowSource,
			[PickerContext = SharedThis(this).ToWeakPtr()](TConstQueryContext<CurrentRowInfo> /*Context*/, const FVirtualPathColumn_Experimental& VirtualPathColumn)
			{
				if (const TSharedPtr<SVerseTypePickerContext> PickerContextPtr = PickerContext.Pin())
				{
					return PickerContextPtr->MatchesSearchText(VirtualPathColumn);
				}
				return true;
			});
	}

	bool SVerseTypePickerContext::MatchesSearchText(const FVirtualPathColumn_Experimental& VirtualPathColumn) const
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

	void SVerseTypePickerContext::OnSearchTextChanged(const FText& InSearchText)
	{
		SearchText = InSearchText;
		if (SearchFilterNode)
		{
			SearchFilterNode->ForceRefresh();
		}
	}

	void SVerseTypePickerContext::OnAssetPickerSelectionChanged(RowHandle Row, ESelectInfo::Type SelectInfo)
	{
		const RowHandle SelectedRow = bSelectAssetValues ? Row : Storage->GetRelationSubject(VerseTypeAssetRelation, Row);
		OnSelectionChanged.ExecuteIfBound(SelectedRow, SelectInfo);
	}
} // namespace UE::Editor::AssetData

#undef LOCTEXT_NAMESPACE
