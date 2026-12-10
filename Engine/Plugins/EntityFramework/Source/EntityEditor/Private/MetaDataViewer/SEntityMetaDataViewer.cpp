// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataViewer/SEntityMetaDataViewer.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataEnabledForTests.h"
#include "EntityMetaDataPackageScan.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Read/EntityMetaDataReaders.h"
#include "EntityWorldMetaData.h"
#include "EntityWorldMetaDataResolvedTree.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "IDetailCustomization.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "MetaDataViewer/EntityMetaDataViewerEntityInfo.h"
#include "MetaDataViewer/SEntityMetaDataGrid.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "EntityMetaDataViewer"

namespace UE::EntityMetaData
{

using Editor::Viewer::FEntityMetaDataEvent;
using Editor::Viewer::FEntityMetaDataEventLine;
using Editor::Viewer::FEntityMetaDataTreeItem;
using Editor::Viewer::FEntityMetaDataViewerTab;
using Editor::Viewer::LexToString;
using Editor::Viewer::MakeObjectNameText;
using Editor::Viewer::SEntityMetaDataViewer;

	static const FName ColumnName(TEXT("Name"));
	static const FName ColumnClass(TEXT("Class"));
	static const FName ColumnPackage(TEXT("Package"));
	static const FName ColumnStorage(TEXT("Storage"));
	static const FName ColumnState(TEXT("State"));
	static const FName ColumnMetadata(TEXT("Metadata"));

	/** The viewer's settings in the editor's per-user ini (GEditorPerProjectIni). */
	static const TCHAR* const SettingsSection = TEXT("EntityMetaDataViewer");
	static const TCHAR* const AutoExpandKey = TEXT("bAutoExpandGrid");

	/** How the entity's record is stored: External, External children, From a save in this editor; and a tooltip explaining each one shown. */
	static FText GetStorageText(const FEntityMetaDataTreeItem& InItem, FText& OutTooltip)
	{
		TArray<FString> Flags;
		TArray<FString> Lines;
		if (InItem.bExternalPackage)
		{
			Flags.Add(TEXT("External"));
			Lines.Add(TEXT("External: the entity is saved in a package of its own (one file per entity)"));
		}
		if (InItem.bHasExternalChildren)
		{
			Flags.Add(TEXT("External children"));
			Lines.Add(TEXT("External children: some of its child entities are saved in packages of their own"));
		}
		if (InItem.bGatheredLive)
		{
			Flags.Add(TEXT("From a save in this editor"));
			Lines.Add(TEXT("From a save in this editor: its package's records were taken from the save that just wrote the package, not read from the file (same contents)"));
		}
		OutTooltip = FText::FromString(FString::Join(Lines, TEXT("\n")));
		return FText::FromString(FString::Join(Flags, TEXT(", ")));
	}

	/** What loading does with the entity, when it differs from a saved entity: Removed at <level>, Not saved by the map; and a tooltip. */
	static FText GetStateText(const FEntityMetaDataTreeItem& InItem, FText& OutTooltip)
	{
		if (InItem.bRemoved)
		{
			OutTooltip = FText::Format(LOCTEXT("StateRemovedTooltip", "Removed at {0}: a level removed this child entity, so loading does not create it"), FText::FromName(InItem.RemovedAt));
			return FText::Format(LOCTEXT("StateRemoved", "Removed at {0}"), FText::FromName(InItem.RemovedAt));
		}
		if (InItem.bNotCreated)
		{
			const FString Issues = InItem.NotCreatedIssues != EIssue::None ? LexToString(InItem.NotCreatedIssues) : FString(TEXT("left out by a removal, or under a record loading does not create"));
			OutTooltip = FText::Format(LOCTEXT("StateNotCreatedTooltip", "Saved, but loading does not create it ({0}): the store holds its record, the resolved tree leaves it out"), FText::FromString(Issues));
			return FText::Format(LOCTEXT("StateNotCreated", "Not created on load ({0})"), FText::FromString(Issues));
		}
		if (InItem.bUnsavedPrefabChild)
		{
			OutTooltip = LOCTEXT("StateNotSavedTooltip", "Not saved by the map: a child of a prefab's template that no package of the map saves (for example a child added to the prefab after the map was saved); loading creates it from the prefab");
			return LOCTEXT("StateNotSaved", "Not saved by the map");
		}
		OutTooltip = FText::GetEmpty();
		return FText::GetEmpty();
	}

	static FText GetClassText(const FTopLevelAssetPath& InClassPath)
	{
		return InClassPath.IsNull() ? LOCTEXT("UnknownClass", "<unknown>") : FText::FromName(InClassPath.GetAssetName());
	}

	/**
	 * The details view's icon of an item's row: created at its own level, inherited from a prefab, not created by loading (removed, left out),
	 * or the alert for a stored entity whose metadata cannot be read.
	 */
	static const FSlateBrush* GetRowIcon(const FEntityMetaDataTreeItem& InItem)
	{
		return FAppStyle::GetBrush(InItem.bRemoved || InItem.bNotCreated ? TEXT("DetailsView.OverrideRemoved") : InItem.UnreadableIssues != EIssue::None ? TEXT("DetailsView.OverrideAlert") : InItem.bCreatedAtThisLevel ? TEXT("DetailsView.OverrideAdded") : TEXT("DetailsView.OverrideInherited"));
	}

	static FText GetRowIconTooltip(const FEntityMetaDataTreeItem& InItem)
	{
		if (InItem.bRemoved)
		{
			return FText::Format(LOCTEXT("TreeRemoved", "Removed at {0}: loading does not create it"), FText::FromName(InItem.RemovedAt));
		}
		if (InItem.bNotCreated)
		{
			return LOCTEXT("TreeNotCreated", "Saved, but loading does not create it: the store holds its record, the resolved tree leaves it out");
		}
		if (InItem.UnreadableIssues != EIssue::None)
		{
			return FText::Format(LOCTEXT("TreeUnreadable", "Its metadata cannot be read ({0}): see the grid"), FText::FromString(LexToString(InItem.UnreadableIssues)));
		}
		// A stored entity without a saved record: either it is inherited and overrides nothing, or its package's record is missing or unreadable
		if (!InItem.bUnsavedPrefabChild && !InItem.bHasSavedRecord)
		{
			return LOCTEXT("TreeNoRecord", "No record of its own: inherited from a prefab with nothing overridden, or its package's record is missing or could not be read (see the grid)");
		}
		return InItem.bCreatedAtThisLevel ? LOCTEXT("TreeCreated", "Created at its own level: its record says so (bCreatedAtThisLevel)") : LOCTEXT("TreeInherited", "Inherited from the prefab its parent is an instance of");
	}

	static UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	/** Shows FEntityMetaDataViewerEntityInfo's paths as wrapping text: the default string value box caps its width and truncates them. */
	class FEntityInfoCustomization : public IDetailCustomization
	{
	public:
		virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override
		{
			IDetailCategoryBuilder& Category = InDetailBuilder.EditCategory(TEXT("Entity"));
			TArray<TSharedRef<IPropertyHandle>> Properties;
			Category.GetDefaultProperties(Properties);
			for (const TSharedRef<IPropertyHandle>& Property : Properties)
			{
				FString Value;
				Property->GetValue(Value);
				Category.AddProperty(Property).CustomWidget()
				.NameContent()
				[
					Property->CreatePropertyNameWidget()
				]
				.ValueContent()
				.MaxDesiredWidth(TOptional<float>())
				[
					SNew(STextBlock)
					.Text(FText::FromString(Value))
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.AutoWrapText(true)
				];
			}
		}
	};

	class SEntityMetaDataRow : public SMultiColumnTableRow<TSharedPtr<FEntityMetaDataTreeItem>>
	{
	public:
		SLATE_BEGIN_ARGS(SEntityMetaDataRow)
		{
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, const TSharedPtr<FEntityMetaDataTreeItem>& InItem)
		{
			Item = InItem;
			FSuperRowType::Construct(FSuperRowType::FArguments(), InOwnerTable);
		}

		/**
		 * Every value a cell shows is read from the item when the cell is drawn: a change set updates a kept item in place
		 * (FEntityMetaDataTreeModel::ApplyTreeChanges), and the tree view keeps the row of an item it still lists. Only what an item never changes
		 * is copied: its name, and whether it is removed or not created (a removed item is made again; a not-created item is kept and refilled,
		 * and stays not created).
		 */
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnId) override
		{
			const TSharedPtr<FEntityMetaDataTreeItem> RowItem = Item;
			if (InColumnId == ColumnName)
			{
				// The name as the Outliner shows it: its unique suffix subdued
				const TSharedRef<SWidget> NameText = MakeObjectNameText(Item->Name.ToString(), { Item->Name }, Item->bRemoved || Item->bNotCreated ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
				NameText->SetToolTipText(TAttribute<FText>::CreateLambda([RowItem]() { return FText::FromString(RowItem->Path.ToString()); }));
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SExpanderArrow, SharedThis(this))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SNew(SImage)
						.Image_Lambda([RowItem]() { return GetRowIcon(*RowItem); })
						.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
						.ToolTipText_Lambda([RowItem]() { return GetRowIconTooltip(*RowItem); })
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						NameText
					];
			}
			if (InColumnId == ColumnClass)
			{
				// A removed child whose class no prefab level's template gives any more
				return SNew(STextBlock)
					.Text_Lambda([RowItem]() { return RowItem->bRemoved && RowItem->ClassPath.IsNull() ? LOCTEXT("RemovedClassNotAvailable", "class not available") : GetClassText(RowItem->ClassPath); })
					.ToolTipText_Lambda([RowItem]() { return RowItem->bRemoved && RowItem->ClassPath.IsNull() ? LOCTEXT("RemovedClassNotAvailableTooltip", "No prefab level's template has a child of this name any more: its class is not known") : FText::FromString(RowItem->ClassPath.ToString()); });
			}
			if (InColumnId == ColumnPackage)
			{
				return SNew(STextBlock)
					.Text_Lambda([RowItem]() { return FText::FromName(RowItem->PackageName); })
					.ToolTipText_Lambda([RowItem]() { return FText::FromName(RowItem->PackageName); });
			}
			if (InColumnId == ColumnStorage)
			{
				return SNew(STextBlock)
					.Text_Lambda([RowItem]()
					{
						FText Tooltip;
						return GetStorageText(*RowItem, Tooltip);
					})
					.ToolTipText_Lambda([RowItem]()
					{
						FText Tooltip;
						GetStorageText(*RowItem, Tooltip);
						return Tooltip;
					});
			}
			if (InColumnId == ColumnState)
			{
				FText Tooltip;
				if (Item->bRemoved)
				{
					// "Removed at <level>" shows the level's name as the Outliner shows it
					const TSharedRef<SWidget> Text = MakeObjectNameText(GetStateText(*Item, Tooltip).ToString(), { Item->RemovedAt }, FSlateColor::UseForeground());
					Text->SetToolTipText(Tooltip);
					return Text;
				}
				return SNew(STextBlock)
					.Text_Lambda([RowItem]()
					{
						FText StateTooltip;
						return GetStateText(*RowItem, StateTooltip);
					})
					.ToolTipText_Lambda([RowItem]()
					{
						FText StateTooltip;
						GetStateText(*RowItem, StateTooltip);
						return StateTooltip;
					});
			}
			if (InColumnId == ColumnMetadata)
			{
				return SNew(STextBlock).Text_Lambda([RowItem]() { return FText::AsNumber(RowItem->NumMetadataStructs); });
			}
			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<FEntityMetaDataTreeItem> Item;
	};

	static const FName ColumnTime(TEXT("Time"));
	static const FName ColumnKind(TEXT("Kind"));
	static const FName ColumnDescription(TEXT("Description"));

	/** A row of the Events panel: an event (time, kind, summary) or one of its lines. */
	template <typename ItemType>
	class SEntityMetaDataEventRow : public SMultiColumnTableRow<TSharedPtr<ItemType>>
	{
		using FSuper = SMultiColumnTableRow<TSharedPtr<ItemType>>;

	public:
		SLATE_BEGIN_ARGS(SEntityMetaDataEventRow)
		{
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, const TSharedPtr<ItemType>& InItem)
		{
			Item = InItem;
			FSuper::Construct(typename FSuper::FArguments(), InOwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnId) override
		{
			const FEntityMetaDataEvent& Event = *Item->Event;
			const bool bIsLine = Item->LineIndex != INDEX_NONE;
			if (InColumnId == ColumnTime)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SExpanderArrow, this->SharedThis(this))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(bIsLine ? FText::GetEmpty() : FText::FromString(Event.Time.ToString(TEXT("%H:%M:%S.%s"))))
					];
			}
			if (InColumnId == ColumnKind)
			{
				return SNew(STextBlock).Text(bIsLine ? FText::GetEmpty() : FText::FromString(LexToString(Event.Kind)));
			}
			if (InColumnId == ColumnDescription)
			{
				const FString& Text = bIsLine ? Event.Lines[Item->LineIndex].Text : Event.Summary;
				return SNew(STextBlock)
					.Text(FText::FromString(Text))
					.ToolTipText(FText::FromString(Text));
			}
			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<ItemType> Item;
	};

	static bool EventMatches(const FEntityMetaDataEvent& InEvent, const FString& InFilterText)
	{
		if (InFilterText.IsEmpty() || InEvent.Summary.Contains(InFilterText) || FString(LexToString(InEvent.Kind)).Contains(InFilterText))
		{
			return true;
		}
		return InEvent.Lines.ContainsByPredicate([&InFilterText](const FEntityMetaDataEventLine& Line)
		{
			return Line.Text.Contains(InFilterText);
		});
	}

	static FAutoConsoleCommand CmdOpenViewer(
		TEXT("SceneGraph.EntityMetaData.Open"),
		TEXT("Opens the Entity Metadata tab: the entity metadata UEntityWorldMetaData holds for the editor world."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (FSlateApplication::IsInitialized())
			{
				FGlobalTabmanager::Get()->TryInvokeTab(FEntityMetaDataViewerTab::TabId);
			}
		})
	);

	void Editor::Viewer::SEntityMetaDataViewer::Construct(const FArguments& InArgs)
	{
		MapChangeHandle = FEditorDelegates::MapChange.AddSP(this, &SEntityMetaDataViewer::OnMapChange);
		if (GConfig != nullptr)
		{
			GConfig->GetBool(SettingsSection, AutoExpandKey, bAutoExpandGrid, GEditorPerProjectIni);
		}

		DetailsBox = SNew(SVerticalBox);

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SAssignNew(SearchBox, SSearchBox)
					.HintText(LOCTEXT("SearchHint", "Filter by entity or class path"))
					.OnTextChanged(this, &SEntityMetaDataViewer::OnFilterTextChanged)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("Refresh", "Refresh"))
					.ToolTipText(LOCTEXT("RefreshTooltip", "Rescan the world's entity metadata from the package files on disk"))
					.OnClicked(this, &SEntityMetaDataViewer::OnRefreshClicked)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("Dump", "Dump"))
					.ToolTipText(LOCTEXT("DumpTooltip", "Write the world's entity metadata to Saved/EntityMetaData (SceneGraph.EntityMetaData.Dump)"))
					.OnClicked(this, &SEntityMetaDataViewer::OnDumpClicked)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					// The options, as the Outliner has them: a gear button with a menu of toggles
					SNew(SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButtonWithIcon")
					.HasDownArrow(false)
					.OnGetMenuContent(this, &SEntityMetaDataViewer::MakeOptionsMenu)
					.ToolTipText(LOCTEXT("OptionsTooltip", "Options of the tree and the grid"))
					.ButtonContent()
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				+ SSplitter::Slot()
				.Value(0.7f)
				[
					MakeStorePanel()
				]
				+ SSplitter::Slot()
				.Value(0.3f)
				[
					MakeEventsPanel()
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f)
			[
				SNew(STextBlock)
				.Text(this, &SEntityMetaDataViewer::GetStatusText)
			]
		];

		EventsChangedHandle = FEntityMetaDataEventLog::Get().OnEventsChanged().AddSP(this, &SEntityMetaDataViewer::OnEventsChanged);
		WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddSP(this, &SEntityMetaDataViewer::OnWorldCleanup);
		EnabledChangedHandle = UE::EntityMetaData::OnEnabledChanged().AddSP(this, &SEntityMetaDataViewer::OnMetaDataEnabledChanged);
		Rebuild();
		RebuildEvents();
	}

	TSharedRef<SWidget> Editor::Viewer::SEntityMetaDataViewer::MakeStorePanel()
	{
		return SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			+ SSplitter::Slot()
			.Value(0.4f)
			[
				SAssignNew(TreeView, STreeView<FItemPtr>)
				.TreeItemsSource(&Model.GetFilteredRoots())
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SEntityMetaDataViewer::OnGenerateRow)
				.OnGetChildren(this, &SEntityMetaDataViewer::OnGetChildren)
				.OnSelectionChanged(this, &SEntityMetaDataViewer::OnSelectionChanged)
				.OnContextMenuOpening(this, &SEntityMetaDataViewer::OnContextMenuOpening)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(ColumnName)
					.DefaultLabel(LOCTEXT("ColumnName", "Entity"))
					.FillWidth(0.3f)
					+ SHeaderRow::Column(ColumnClass)
					.DefaultLabel(LOCTEXT("ColumnClass", "Class"))
					.FillWidth(0.2f)
					+ SHeaderRow::Column(ColumnPackage)
					.DefaultLabel(LOCTEXT("ColumnPackage", "Package"))
					.FillWidth(0.25f)
					+ SHeaderRow::Column(ColumnStorage)
					.DefaultLabel(LOCTEXT("ColumnStorage", "Storage"))
					.DefaultTooltip(LOCTEXT("ColumnStorageTooltip", "How the entity's record is stored"))
					.FillWidth(0.1f)
					+ SHeaderRow::Column(ColumnState)
					.DefaultLabel(LOCTEXT("ColumnState", "State"))
					.DefaultTooltip(LOCTEXT("ColumnStateTooltip", "What loading does with the entity, when it differs from a saved entity: removed by a level, not created on load (the store holds the entity, with or without a record of its own, and loading does not create it), or a child of a prefab's template that no package of the map saves"))
					.FillWidth(0.1f)
					+ SHeaderRow::Column(ColumnMetadata)
					.DefaultLabel(LOCTEXT("ColumnMetadata", "Metadata"))
					.FillWidth(0.05f)
				)
			]
			+ SSplitter::Slot()
			.Value(0.6f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						// Filled by RefreshGrid: the line's names as the Outliner shows them
						SAssignNew(GridHeaderBox, SBox)
						.ToolTipText(this, &SEntityMetaDataViewer::GetGridHeaderText)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 0.0f, 4.0f, 4.0f)
				[
					// The view switch: one meaning per view, never both in one grid
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SSegmentedControl<EGridView>)
						.Value_Lambda([this]() { return GetGridView(); })
						.OnValueChanged_Lambda([this](EGridView View) { SetGridView(View); })
						+ SSegmentedControl<EGridView>::Slot(EGridView::Result)
						.Text(LOCTEXT("ViewResult", "Result"))
						.ToolTip(LOCTEXT("ViewResultTooltip", "What the entity ends up with: the composed value (every level folded, what loading builds), then each level's value with every farther level applied, then the class defaults"))
						+ SSegmentedControl<EGridView>::Slot(EGridView::SavedRecords)
						.Text(LOCTEXT("ViewSavedRecords", "Saved records"))
						.ToolTip(LOCTEXT("ViewSavedRecordsTooltip", "What each level's own record saved, by Verse name: nothing inherited, nothing composed"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SCheckBox)
						.Visibility_Lambda([this]() { return GetGridView() == EGridView::SavedRecords ? EVisibility::Visible : EVisibility::Collapsed; })
						.IsChecked_Lambda([this]() { return GetOnlyEntityLevel() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { SetOnlyEntityLevel(State == ECheckBoxState::Checked); })
						.ToolTipText(LOCTEXT("OnlyEntityLevelTooltip", "Only the entity's own level: what its record in the map saved"))
						[
							SNew(STextBlock)
							.Text(LOCTEXT("OnlyEntityLevel", "Only this entity's level"))
						]
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SAssignNew(Grid, SEntityMetaDataGrid)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.MaxHeight(300.0f)
				.Padding(2.0f)
				[
					SNew(SExpandableArea)
					.AreaTitle(LOCTEXT("OtherMetadata", "Other metadata"))
					.InitiallyCollapsed(true)
					.BodyContent()
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							DetailsBox.ToSharedRef()
						]
					]
				]
			];
	}

	Editor::Viewer::SEntityMetaDataViewer::~SEntityMetaDataViewer()
	{
		Unbind();
		FEditorDelegates::MapChange.Remove(MapChangeHandle);
		FEntityMetaDataEventLog::Get().OnEventsChanged().Remove(EventsChangedHandle);
		FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
		UE::EntityMetaData::OnEnabledChanged().Remove(EnabledChangedHandle);
	}

	void Editor::Viewer::SEntityMetaDataViewer::AddReferencedObjects(FReferenceCollector& Collector)
	{
		for (const TSharedPtr<FStructOnScope>& Struct : DetailsStructs)
		{
			if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(Struct->GetStruct()))
			{
				Collector.AddPropertyReferencesWithStructARO(ScriptStruct, Struct->GetStructMemory());
			}
		}
		// The grid's records: copies of composed records, which hold the classes of their components
		if (LevelsReport.Composed.IsSet())
		{
			Collector.AddPropertyReferencesWithStructARO(FEntityMetaDataComposedRecord::StaticStruct(), &LevelsReport.Composed.GetValue());
		}
		Collector.AddPropertyReferencesWithStructARO(FEntityMetaDataComposedRecord::StaticStruct(), &LevelsReport.ClassDefaults);
		for (Read::FEntityInheritanceLevelsReport::FLevel& Level : LevelsReport.Levels)
		{
			if (Level.Composed.IsSet())
			{
				Collector.AddPropertyReferencesWithStructARO(FEntityMetaDataComposedRecord::StaticStruct(), &Level.Composed.GetValue());
			}
		}
	}

	FString Editor::Viewer::SEntityMetaDataViewer::GetReferencerName() const
	{
		return TEXT("UE::EntityMetaData::Editor::Viewer::SEntityMetaDataViewer");
	}

	void Editor::Viewer::SEntityMetaDataViewer::Rebuild()
	{
		bTreeRebuildPending = false;
		// Every item is made again from the tree and the store as they are now
		bStoreChangesPending = false;
		StoreEntitiesChanged.Reset();
		Bind();

		TSet<FItemPtr> ExpandedItems;
		TreeView->GetExpandedItems(ExpandedItems);
		// A store entity loading does not create by its record: another item may have its path
		TSet<FSoftObjectPath> ExpandedPaths;
		TArray<TPair<FEntityMetaDataId, FSoftObjectPath>> ExpandedNotCreated;
		for (const FItemPtr& Item : ExpandedItems)
		{
			if (Item->bNotCreated)
			{
				ExpandedNotCreated.Emplace(Item->StoreEntityId, Item->Path);
			}
			else
			{
				ExpandedPaths.Add(Item->Path);
			}
		}

		if (Read::FResolvedEntityTree* Tree = GetResolvedTree())
		{
			Model.Build(*Tree, TreeOptions);
		}
		else
		{
			Model.Reset();
		}

		// The items are new objects: expansion and selection carry over by entity path
		TreeView->ClearExpandedItems();
		for (const FSoftObjectPath& Path : ExpandedPaths)
		{
			if (const FItemPtr Item = Model.FindItem(Path))
			{
				TreeView->SetItemExpansion(Item, true);
			}
		}
		for (const TPair<FEntityMetaDataId, FSoftObjectPath>& NotCreated : ExpandedNotCreated)
		{
			if (const FItemPtr Item = FindNotCreatedItem(NotCreated.Key, NotCreated.Value))
			{
				TreeView->SetItemExpansion(Item, true);
			}
		}
		if (!Model.GetFilterText().IsEmpty())
		{
			ExpandAll(Model.GetFilteredRoots());
		}
		TreeView->RequestTreeRefresh();

		{
			TGuardValue<bool> RestoringSelection(bRestoringSelection, true);
			const FItemPtr Selected = GetSelectedItem();
			SelectedItem = Selected;
			if (Selected.IsValid())
			{
				SelectedStoreEntityNotCreated = Selected->bNotCreated ? Selected->StoreEntityId : FEntityMetaDataId();
				bSelectionNotCreated = Selected->bNotCreated;
				bSelectionRemoved = Selected->bRemoved;
				bSelectionUnsavedPrefabChild = Selected->bUnsavedPrefabChild;
				// The tree view drops a selected item it cannot reach on its next tick: an ancestor an option had hidden comes back collapsed
				for (FItemPtr Parent = Selected->Parent.Pin(); Parent.IsValid(); Parent = Parent->Parent.Pin())
				{
					TreeView->SetItemExpansion(Parent, true);
				}
				TreeView->SetSelection(Selected, ESelectInfo::Direct);
			}
			else
			{
				TreeView->ClearSelection();
			}
		}
		bStoreEntityIdsStale = false;
		RefreshDetails();
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::SEntityMetaDataViewer::FindNotCreatedItem(FEntityMetaDataId InStoreEntityId, const FSoftObjectPath& InPath) const
	{
		// By its record while the ids are the model's store's, and only when it is still at the path remembered with it: another store reuses ids
		if (!bStoreEntityIdsStale && InStoreEntityId.IsSet())
		{
			if (const FItemPtr NotCreated = Model.FindNotCreatedItem(InStoreEntityId); NotCreated.IsValid() && NotCreated->Path == InPath)
			{
				return NotCreated;
			}
		}
		// By path, among the not-created items: another item of the same path (a removed child) may be the one listed there
		return Model.FindNotCreatedItem(InPath);
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::SEntityMetaDataViewer::GetSelectedItem() const
	{
		// The item selected while the model still lists it: a change set keeps the item of a kept node, and of a record still not created
		if (const FItemPtr Item = SelectedItem.Pin(); Model.Contains(Item))
		{
			return Item;
		}
		// Made again (a rebuild) or taken out: a store entity loading does not create by its record, whose path another item may hold; the rest by path
		if (bSelectionNotCreated)
		{
			if (const FItemPtr NotCreated = FindNotCreatedItem(SelectedStoreEntityNotCreated, SelectedPath))
			{
				return NotCreated;
			}
			// Hidden by the options: no item (the selection is kept and comes back with the option), not another item of the same path
			if (!TreeOptions.bShowStoreEntitiesNotCreated)
			{
				return nullptr;
			}
		}
		// While an option hides the selected item, a not-created record does not stand in for it when it has its path: the selection is
		// kept and comes back with the option. Example: the removed child Wheel is selected and "Show removed" is turned off
		const FItemPtr ByPath = Model.FindItem(SelectedPath);
		const bool bSelectionHiddenByOption = (bSelectionRemoved && !TreeOptions.bShowRemoved) || (bSelectionUnsavedPrefabChild && !TreeOptions.bShowUnsavedPrefabChildren);
		return ByPath.IsValid() && ByPath->bNotCreated && !bSelectionNotCreated && bSelectionHiddenByOption ? nullptr : ByPath;
	}

	void Editor::Viewer::SEntityMetaDataViewer::Bind()
	{
		// The subsystems may have been created since the log started: a test turning SceneGraph.EntityMetaData.Enabled on
		FEntityMetaDataEventLog::Get().Rebind();
#if WITH_DEV_AUTOMATION_TESTS
		if (TreeForTests != nullptr)
		{
			if (!TreeChangedHandle.IsValid())
			{
				TreeChangedHandle = TreeForTests->OnChanged().AddSP(this, &SEntityMetaDataViewer::OnTreeChanged);
				TreeRebuiltHandle = TreeForTests->OnRebuilt().AddSP(this, &SEntityMetaDataViewer::OnTreeRebuilt);
			}
			return;
		}
#endif

		UEntityWorldMetaData* Current = UEntityWorldMetaData::Get(GetEditorWorld());
		UEntityWorldMetaDataResolvedTree* CurrentTree = UEntityWorldMetaDataResolvedTree::Get(GetEditorWorld());
		if (Current == WorldMetaData.Get() && CurrentTree == ResolvedTree.Get() && (!CurrentTree || TreeChangedHandle.IsValid()))
		{
			return;
		}

		Unbind();
		WorldMetaData = Current;
		ResolvedTree = CurrentTree;
		if (Current != nullptr)
		{
			StoreChangedHandle = Current->OnStoreChanged().AddSP(this, &SEntityMetaDataViewer::OnStoreChanged);
		}
		// The tree is built here if nobody asked for it yet
		if (Read::FResolvedEntityTree* Tree = GetResolvedTree())
		{
			TreeChangedHandle = Tree->OnChanged().AddSP(this, &SEntityMetaDataViewer::OnTreeChanged);
			TreeRebuiltHandle = Tree->OnRebuilt().AddSP(this, &SEntityMetaDataViewer::OnTreeRebuilt);
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::Unbind()
	{
		// The store the items were made from goes with the tree: its ids name nothing, or another entity, in the next one
		bStoreEntityIdsStale = true;
		SelectedStoreEntityNotCreated = FEntityMetaDataId();
		// A tree removed with its subsystem (the metadata turned off) is out of reach: the bindings went with it when it was destroyed
		if (Read::FResolvedEntityTree* Tree = GetResolvedTree())
		{
			Tree->OnChanged().Remove(TreeChangedHandle);
			Tree->OnRebuilt().Remove(TreeRebuiltHandle);
		}
		if (UEntityWorldMetaData* Subsystem = WorldMetaData.Get())
		{
			Subsystem->OnStoreChanged().Remove(StoreChangedHandle);
		}
		TreeChangedHandle.Reset();
		TreeRebuiltHandle.Reset();
		StoreChangedHandle.Reset();
		bStoreChangesPending = false;
		StoreEntitiesChanged.Reset();
		ResolvedTree.Reset();
		WorldMetaData.Reset();
	}

	Read::FResolvedEntityTree* Editor::Viewer::SEntityMetaDataViewer::GetResolvedTree() const
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (TreeForTests != nullptr)
		{
			return TreeForTests;
		}
#endif
		UEntityWorldMetaDataResolvedTree* Subsystem = ResolvedTree.Get();
		return Subsystem != nullptr && Subsystem->HasTree() ? Subsystem->GetTree() : nullptr;
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnMapChange(uint32 MapChangeFlags)
	{
		// The other flags come with a map teardown or rebuild, which OnWorldCleanup and the store's notifications cover
		if ((MapChangeFlags & MapChangeEventFlags::NewMap) != 0)
		{
			Rebuild();
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
	{
		// The world's subsystems are still initialized: OnWorldCleanup is broadcast before they are. The editor world counts bound or not: the
		// copies the side panel and the grid hold outlive the subsystems they were read from (the metadata turned off, then collected)
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		const UEntityWorldMetaDataResolvedTree* TreeSubsystem = ResolvedTree.Get();
		const bool bBoundToWorld = (Subsystem != nullptr && Subsystem->GetWorld() == World) || (TreeSubsystem != nullptr && TreeSubsystem->GetWorld() == World);
		if (World == nullptr || (!bBoundToWorld && World != GetEditorWorld()))
		{
			return;
		}
#if WITH_DEV_AUTOMATION_TESTS
		// A tree of a hand-made store holds nothing of the world
		if (TreeForTests != nullptr)
		{
			return;
		}
#endif

		// Before the garbage collection that checks the world is gone: the details' and the grid's copies must not keep the world's objects alive
		ReleaseTree();
	}

	void Editor::Viewer::SEntityMetaDataViewer::ReleaseTree()
	{
		Unbind();
		Model.Reset();
		TreeView->RequestTreeRefresh();
		RefreshDetails();
		LevelsReport = Read::FEntityInheritanceLevelsReport();
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnMetaDataEnabledChanged(bool bInEnabled)
	{
#if WITH_DEV_AUTOMATION_TESTS
		// A tree of a hand-made store does not depend on the setting
		if (TreeForTests != nullptr)
		{
			return;
		}
#endif
		if (!bInEnabled)
		{
			ReleaseTree();
			return;
		}
		// The tree subsystem is created by another listener of the same event, in an order nothing specifies
		RequestDeferredRebuild(/*bTree*/ true, /*bEvents*/ false);
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnTreeChanged(const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges)
	{
		const FItemPtr SelectedBefore = GetSelectedItem();
		const Read::FResolvedEntityId SelectedNode = SelectedBefore.IsValid() ? SelectedBefore->Node : Read::FResolvedEntityId();
		// The store changes received since the last change set are shown by this one
		const TSet<FEntityMetaDataId> StoreEntitiesChangedNow = MoveTemp(StoreEntitiesChanged);
		StoreEntitiesChanged.Reset();
		Model.ApplyTreeChanges(InTree, InChanges, TreeOptions);

		// The side panel reads the selected entity again when the change set reaches it: removed, dirty (alone or with an ancestor's subtree),
		// listed again as another item, or, for a store entity loading does not create, its record changed
		const FItemPtr SelectedAfter = GetSelectedItem();
		SelectedItem = SelectedAfter;
		if (SelectedAfter.IsValid())
		{
			SelectedPath = SelectedAfter->Path;
			SelectedStoreEntityNotCreated = SelectedAfter->bNotCreated ? SelectedAfter->StoreEntityId : FEntityMetaDataId();
			bSelectionNotCreated = SelectedAfter->bNotCreated;
			bSelectionRemoved = SelectedAfter->bRemoved;
			bSelectionUnsavedPrefabChild = SelectedAfter->bUnsavedPrefabChild;
		}
		bool bSelectionChanged = SelectedAfter != SelectedBefore;
		if (SelectedAfter.IsValid() && SelectedAfter->bNotCreated && StoreEntitiesChangedNow.Contains(SelectedAfter->StoreEntityId))
		{
			bSelectionChanged = true;
		}
		// The tree view drops a selected item it cannot reach on its next tick, and a change set can make the item of any ancestor again,
		// collapsed, while it keeps the selected item: the ancestors are expanded after every change set, as Rebuild and SelectEntity do
		if (SelectedAfter.IsValid())
		{
			for (FItemPtr Parent = SelectedAfter->Parent.Pin(); Parent; Parent = Parent->Parent.Pin())
			{
				TreeView->SetItemExpansion(Parent, true);
			}
		}
		for (const Read::FResolvedEntityUpdated& Updated : InChanges.Updated)
		{
			for (Read::FResolvedEntityId Node = SelectedNode; Node.IsSet() && !bSelectionChanged; Node = InTree.GetParent(Node))
			{
				bSelectionChanged = Node == Updated.Id && (Updated.bSubtree || Node == SelectedNode);
			}
		}

		if (!Model.GetFilterText().IsEmpty())
		{
			ExpandAll(Model.GetFilteredRoots());
		}
		TreeView->RequestTreeRefresh();
		if (bSelectionChanged)
		{
			{
				TGuardValue<bool> RestoringSelection(bRestoringSelection, true);
				if (SelectedAfter.IsValid())
				{
					TreeView->SetSelection(SelectedAfter, ESelectInfo::Direct);
				}
				else
				{
					TreeView->ClearSelection();
				}
			}
			RefreshDetails();
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnTreeRebuilt(const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges)
	{
		// A Refresh (the viewer's button, the console command): every entity has a new store entity id; the items are made again, expansion and
		// selection restored by path
		bStoreEntityIdsStale = true;
		SelectedStoreEntityNotCreated = FEntityMetaDataId();
		Rebuild();
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnStoreChanged(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges)
	{
		for (const TArray<FEntityMetaDataId>* Ids : { &InChanges.Added, &InChanges.Updated, &InChanges.Reparented, &InChanges.Removed })
		{
			StoreEntitiesChanged.Append(*Ids);
		}
		bStoreChangesPending = true;
		RequestDeferredRebuild(/*bTree*/ false, /*bEvents*/ false);
	}

	bool Editor::Viewer::SEntityMetaDataViewer::ApplyStoreChanges()
	{
		Read::FResolvedEntityTree* Tree = GetResolvedTree();
		if (Tree != nullptr && Tree->IsUpdating())
		{
			return false;
		}
		bStoreChangesPending = false;
		if (Tree != nullptr)
		{
			// A change set of the tree shows the store changes and takes them (OnTreeChanged), as the items made again do (OnTreeRebuilt)
			Tree->FlushPendingChanges();
			// Read again: a listener of the flush that turns the metadata off removes the tree with its subsystem
			Tree = GetResolvedTree();
		}
		// The store changed again during the flush (a listener of the tree saved a prefab): the tree has not applied that change, so the ids are
		// kept for the next run, which that store change asked for
		if (Tree != nullptr && Tree->HasPendingChanges())
		{
			bStoreChangesPending = true;
			return false;
		}
		// Still there: the tree had no change set, so the store changes reached no node
		if (Tree != nullptr && !StoreEntitiesChanged.IsEmpty())
		{
			OnTreeChanged(*Tree, Read::FResolvedEntityTreeChanges());
		}
		StoreEntitiesChanged.Reset();
		return true;
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnEventsChanged()
	{
		RequestDeferredRebuild(/*bTree*/ false, /*bEvents*/ true);
	}

	void Editor::Viewer::SEntityMetaDataViewer::RequestDeferredRebuild(bool bInTree, bool bInEvents)
	{
		bTreeRebuildPending |= bInTree;
		bEventsRebuildPending |= bInEvents;
		if (!DeferredRebuildTimer.IsValid())
		{
			DeferredRebuildTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SEntityMetaDataViewer::OnDeferredRebuild));
		}
	}

	EActiveTimerReturnType Editor::Viewer::SEntityMetaDataViewer::OnDeferredRebuild(double InCurrentTime, float InDeltaTime)
	{
		const TWeakPtr<FActiveTimerHandle> ThisTimer = DeferredRebuildTimer;
		DeferredRebuildTimer.Reset();
		if (bTreeRebuildPending)
		{
			Rebuild();
		}
		if (bEventsRebuildPending)
		{
			RebuildEvents();
		}
		if (bStoreChangesPending && !ApplyStoreChanges() && !DeferredRebuildTimer.IsValid())
		{
			// The tree is updating (this tick runs inside its flush), or its flush left changes pending: asked again at the next tick, by this
			// timer unless another was registered since
			DeferredRebuildTimer = ThisTimer;
			return EActiveTimerReturnType::Continue;
		}
		return EActiveTimerReturnType::Stop;
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnFilterTextChanged(const FText& Text)
	{
		Model.SetFilterText(Text.ToString());
		if (!Model.GetFilterText().IsEmpty())
		{
			ExpandAll(Model.GetFilteredRoots());
		}
		TreeView->RequestTreeRefresh();
	}

	FReply Editor::Viewer::SEntityMetaDataViewer::OnRefreshClicked()
	{
		Bind();
		if (UEntityWorldMetaData* Subsystem = WorldMetaData.Get())
		{
			// The event log records the rebuild itself (OnStoreRebuilt)
			Subsystem->Refresh();
		}
		// Read after the refresh: a listener of the rebuild that turns the metadata off removes the tree with its subsystem
		Read::FResolvedEntityTree* Tree = GetResolvedTree();
		if (Tree != nullptr)
		{
			// The tree binds every node again at once and broadcasts OnRebuilt, which rebuilds the items (OnTreeRebuilt)
			Tree->FlushPendingChanges();
		}
		else
		{
			Rebuild();
		}
		return FReply::Handled();
	}

	FReply Editor::Viewer::SEntityMetaDataViewer::OnDumpClicked()
	{
		if (UWorld* World = GetEditorWorld(); World && GEngine)
		{
			GEngine->Exec(World, TEXT("SceneGraph.EntityMetaData.Dump"));
		}
		return FReply::Handled();
	}

	FText Editor::Viewer::SEntityMetaDataViewer::GetStatusText() const
	{
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		if (!Subsystem)
		{
			if (!UE::EntityMetaData::IsEnabled())
			{
				return LOCTEXT("MetaDataDisabled", "Entity metadata is off: set SceneGraph.EntityMetaData.Enabled=1 in the [ConsoleVariables] of an ini or on the command line (-dpcvars), then restart the editor");
			}
			return LOCTEXT("NoMetaData", "No entity metadata for the editor world");
		}

		const FEntityMetaDataStore& Store = Subsystem->GetStore();
		// Listed only with the option on, as the other counts of the line
		const int32 NumUnsavedPrefabChildrenListed = TreeOptions.bShowUnsavedPrefabChildren ? Model.NumUnsavedPrefabChildren() : 0;
		if (Model.GetFilterText().IsEmpty())
		{
			return FText::Format(LOCTEXT("Status", "{0} entities ({1} prefab children the map does not save, {2} removed and {3} entities loading does not create listed), {4} roots"), FText::AsNumber(Model.Num()), FText::AsNumber(NumUnsavedPrefabChildrenListed), FText::AsNumber(Model.NumRemoved()), FText::AsNumber(Model.NumNotCreatedItems()), FText::AsNumber(Store.NumRoots()));
		}
		return FText::Format(LOCTEXT("StatusFiltered", "{0} entities ({1} prefab children the map does not save, {2} removed and {3} entities loading does not create listed), {4} roots, {5} shown"), FText::AsNumber(Model.Num()), FText::AsNumber(NumUnsavedPrefabChildrenListed), FText::AsNumber(Model.NumRemoved()), FText::AsNumber(Model.NumNotCreatedItems()), FText::AsNumber(Store.NumRoots()), FText::AsNumber(Model.NumFiltered()));
	}

	TSharedRef<ITableRow> Editor::Viewer::SEntityMetaDataViewer::OnGenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(SEntityMetaDataRow, OwnerTable, Item);
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnGetChildren(FItemPtr Item, TArray<FItemPtr>& OutChildren)
	{
		OutChildren = Item->FilteredChildren;
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnSelectionChanged(FItemPtr InItem, ESelectInfo::Type InSelectInfo)
	{
		if (bRestoringSelection)
		{
			return;
		}
		SelectedPath = InItem ? InItem->Path : FSoftObjectPath();
		SelectedItem = InItem;
		SelectedStoreEntityNotCreated = InItem && InItem->bNotCreated ? InItem->StoreEntityId : FEntityMetaDataId();
		bSelectionNotCreated = InItem && InItem->bNotCreated;
		bSelectionRemoved = InItem && InItem->bRemoved;
		bSelectionUnsavedPrefabChild = InItem && InItem->bUnsavedPrefabChild;
		RefreshDetails();
	}

	TSharedPtr<SWidget> Editor::Viewer::SEntityMetaDataViewer::OnContextMenuOpening()
	{
		const TArray<FItemPtr> Selection = TreeView->GetSelectedItems();
		if (Selection.IsEmpty())
		{
			return nullptr;
		}
		const FItemPtr& Item = Selection[0];

		FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyPath", "Copy Entity Path"),
			LOCTEXT("CopyPathTooltip", "Copy the entity's full object path"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SEntityMetaDataViewer::CopyToClipboard, Item->Path.ToString())));
		if (!Item->ClassPath.IsNull())
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("CopyClassPath", "Copy Class Path"),
				LOCTEXT("CopyClassPathTooltip", "Copy the path of the entity's class"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SEntityMetaDataViewer::CopyToClipboard, Item->ClassPath.ToString())));
		}
		if (!Item->PackageName.IsNone())
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("BrowseToPackage", "Browse to Package"),
				LOCTEXT("BrowseToPackageTooltip", "Show the package that saves the entity in the Content Browser"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SEntityMetaDataViewer::BrowseToPackage, Item->PackageName)));
		}
		return MenuBuilder.MakeWidget();
	}

	void Editor::Viewer::SEntityMetaDataViewer::ExpandAll(const TArray<FItemPtr>& InItems)
	{
		for (const FItemPtr& Item : InItems)
		{
			TreeView->SetItemExpansion(Item, true);
			ExpandAll(Item->FilteredChildren);
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::CopyToClipboard(FString InText) const
	{
		FPlatformApplicationMisc::ClipboardCopy(*InText);
	}

	void Editor::Viewer::SEntityMetaDataViewer::BrowseToPackage(FName InPackageName) const
	{
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByPackageName(InPackageName, Assets, /*bIncludeOnlyOnDiskAssets*/ true);
		if (!Assets.IsEmpty())
		{
			FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
			ContentBrowser.Get().SyncBrowserToAssets(Assets);
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::RefreshGrid()
	{
		LevelsReport = Read::FEntityInheritanceLevelsReport();
		GridModel.Reset();
		GridHeaderText = LOCTEXT("GridNoSelection", "Select an entity to see its values, level by level.");
		GridHeaderNames.Reset();

		Read::FResolvedEntityTree* Tree = GetResolvedTree();
		const FItemPtr Item = GetSelectedItem();
		if (Item.IsValid())
		{
			// Every line about the entity starts with its name
			GridHeaderNames.Add(Item->Name);
		}
		else if (!SelectedPath.IsNull())
		{
			// The selection is kept while the tree does not list the entity: ticking the option again brings the entity and its selection back
			GridHeaderText = LOCTEXT("GridNotInTree", "Not in the tree: hidden by the current options, or no longer in the store.");
		}
		if (Item.IsValid() && Item->bNotCreated)
		{
			// A store entity loading does not create: its levels read from the store by its record, as for a node
			const FText Issues = Item->NotCreatedIssues != EIssue::None ? FText::FromString(LexToString(Item->NotCreatedIssues)) : LOCTEXT("GridNotCreatedNoIssue", "left out by a removal, or under a record loading does not create");
			if (Tree != nullptr && Tree->GetStore().IsValid(Item->StoreEntityId))
			{
				// As for a node: levels with no composed record still fill the grid
				Read::GetEntityLevelsReport(Tree->GetStore(), Item->StoreEntityId, Tree->GetClassMetaData(), LevelsReport);
				if (!LevelsReport.Levels.IsEmpty() || LevelsReport.Composed.IsSet())
				{
					GridModel.Build(LevelsReport, GridOptions);
				}
			}
			GridHeaderText = FText::Format(LOCTEXT("GridNotCreated", "{0}: in the store, but loading does not create it ({1})"), FText::FromName(Item->Name), Issues);
		}
		else if (Item.IsValid() && Item->bRemoved)
		{
			GridHeaderText = FText::Format(LOCTEXT("GridRemoved", "{0}: removed at {1} (loading does not create it: nothing to read)"), FText::FromName(Item->Name), FText::FromName(Item->RemovedAt));
			GridHeaderNames.Add(Item->RemovedAt);
		}
		else if (Tree != nullptr && Item.IsValid())
		{
			// Read when selected, for this entity only: each of its levels read again with the inputs compose used (GetEntityLevelsReport)
			const bool bVisited = Tree->IsValid(Item->Node);
			if (bVisited)
			{
				Read::GetEntityLevelsReport(*Tree, Item->Node, LevelsReport);
			}
			if (!bVisited)
			{
				GridHeaderText = LOCTEXT("GridEntityGone", "The entity is no longer in the resolved tree.");
				GridHeaderNames.Reset();
			}
			else if (LevelsReport.Levels.IsEmpty() && !LevelsReport.Composed.IsSet())
			{
				GridHeaderText = FText::Format(LOCTEXT("GridNotComposed", "{0}: no level records (its store is not composed yet, or no level has a record)"), FText::FromName(Item->Name));
			}
			else
			{
				GridModel.Build(LevelsReport, GridOptions);
				GridHeaderText = FText::Format(LOCTEXT("GridHeader", "{0}{1}: {2}"), FText::FromName(Item->Name), Item->bUnsavedPrefabChild ? LOCTEXT("GridUnsavedPrefabChild", " (a prefab child the map does not save)") : FText::GetEmpty(), FText::FromString(LexToString(LevelsReport.EntityReadResult.Status)));
			}
		}
		if (GridHeaderBox.IsValid())
		{
			GridHeaderBox->SetContent(MakeObjectNameText(GridHeaderText.ToString(), GridHeaderNames, FSlateColor::UseForeground()));
		}
		if (Grid.IsValid())
		{
			Grid->SetModel(GridModel, bAutoExpandGrid);
		}
	}

	FText Editor::Viewer::SEntityMetaDataViewer::GetGridHeaderText() const
	{
		return GridHeaderText;
	}

	void Editor::Viewer::SEntityMetaDataViewer::RebuildGridFromLevelsReport()
	{
		GridModel.Reset();
		if (!LevelsReport.Levels.IsEmpty() || LevelsReport.Composed.IsSet())
		{
			GridModel.Build(LevelsReport, GridOptions);
		}
		if (Grid.IsValid())
		{
			Grid->SetModel(GridModel, bAutoExpandGrid);
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetShowInheritedFields(bool bInShow)
	{
		GridOptions.bShowInheritedFields = bInShow;
		RebuildGridFromLevelsReport();
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetGridView(EGridView InView)
	{
		if (GridOptions.View != InView)
		{
			// The tree and its selection are left as they are: only the grid is rebuilt
			GridOptions.View = InView;
			RebuildGridFromLevelsReport();
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetOnlyEntityLevel(bool bInOnly)
	{
		GridOptions.bOnlyEntityLevel = bInOnly;
		RebuildGridFromLevelsReport();
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetAutoExpand(bool bInAutoExpand)
	{
		bAutoExpandGrid = bInAutoExpand;
		if (GConfig != nullptr)
		{
			GConfig->SetBool(SettingsSection, AutoExpandKey, bAutoExpandGrid, GEditorPerProjectIni);
		}
		if (Grid.IsValid())
		{
			Grid->SetModel(GridModel, bAutoExpandGrid);
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetShowUnsavedPrefabChildren(bool bInShow)
	{
		if (TreeOptions.bShowUnsavedPrefabChildren != bInShow)
		{
			TreeOptions.bShowUnsavedPrefabChildren = bInShow;
			Rebuild();
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetShowStoreEntitiesNotCreated(bool bInShow)
	{
		if (TreeOptions.bShowStoreEntitiesNotCreated != bInShow)
		{
			TreeOptions.bShowStoreEntitiesNotCreated = bInShow;
			Rebuild();
		}
	}

	void Editor::Viewer::SEntityMetaDataViewer::SetShowRemoved(bool bInShow)
	{
		if (TreeOptions.bShowRemoved == bInShow && GridOptions.bShowRemoved == bInShow)
		{
			return;
		}
		// The tree's removed entities and the grid's removed components follow the one option; Rebuild refreshes the grid too
		TreeOptions.bShowRemoved = bInShow;
		GridOptions.bShowRemoved = bInShow;
		Rebuild();
	}

	TSharedRef<SWidget> Editor::Viewer::SEntityMetaDataViewer::MakeOptionsMenu()
	{
		// Stays open on a toggle, so several options can be changed in a row
		FMenuBuilder Menu(/*bInShouldCloseWindowAfterMenuSelection*/ false, nullptr);
		Menu.BeginSection(TEXT("Tree"), LOCTEXT("OptionsTree", "Tree"));
		Menu.AddMenuEntry(TAttribute<FText>::CreateSP(this, &SEntityMetaDataViewer::GetShowUnsavedPrefabChildrenText), LOCTEXT("ShowUnsavedPrefabChildrenTooltip", "Children a prefab's template has that no package of this map saves (for example a child added to the prefab after the map was saved): loading creates them from the prefab."), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this]() { SetShowUnsavedPrefabChildren(!GetShowUnsavedPrefabChildren()); }), FCanExecuteAction(), FIsActionChecked::CreateLambda([this]() { return GetShowUnsavedPrefabChildren(); })), NAME_None, EUserInterfaceActionType::ToggleButton);
		Menu.AddMenuEntry(LOCTEXT("ShowRemoved", "Show removed"), LOCTEXT("ShowRemovedTooltip", "Keep what a level removed, greyed: the child entities in the tree, the components in the grid"), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this]() { SetShowRemoved(!GetShowRemoved()); }), FCanExecuteAction(), FIsActionChecked::CreateLambda([this]() { return GetShowRemoved(); })), NAME_None, EUserInterfaceActionType::ToggleButton);
		Menu.AddMenuEntry(TAttribute<FText>::CreateSP(this, &SEntityMetaDataViewer::GetShowStoreEntitiesNotCreatedText), LOCTEXT("ShowStoreEntitiesNotCreatedTooltip", "Entities the store holds that loading does not create (their template child is gone, their class is missing, or their parent's level removed them), with every entity the store holds under them, greyed."), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this]() { SetShowStoreEntitiesNotCreated(!GetShowStoreEntitiesNotCreated()); }), FCanExecuteAction(), FIsActionChecked::CreateLambda([this]() { return GetShowStoreEntitiesNotCreated(); })), NAME_None, EUserInterfaceActionType::ToggleButton);
		Menu.EndSection();
		Menu.BeginSection(TEXT("Grid"), LOCTEXT("OptionsGrid", "Grid"));
		Menu.AddMenuEntry(LOCTEXT("ShowInherited", "Show inherited fields"), LOCTEXT("ShowInheritedTooltip", "Also list every field of the metadata structs: the ones no level sets are greyed, with their class default"), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this]() { SetShowInheritedFields(!GetShowInheritedFields()); }), FCanExecuteAction(), FIsActionChecked::CreateLambda([this]() { return GetShowInheritedFields(); })), NAME_None, EUserInterfaceActionType::ToggleButton);
		Menu.AddMenuEntry(LOCTEXT("AutoExpand", "Auto-expand"), LOCTEXT("AutoExpandTooltip", "Open every row of the grid when an entity is selected: components, subobjects, structs and metadata structs (the removed components stay closed)"), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this]() { SetAutoExpand(!GetAutoExpand()); }), FCanExecuteAction(), FIsActionChecked::CreateLambda([this]() { return GetAutoExpand(); })), NAME_None, EUserInterfaceActionType::ToggleButton);
		Menu.EndSection();
		return Menu.MakeWidget();
	}

	FText Editor::Viewer::SEntityMetaDataViewer::GetShowStoreEntitiesNotCreatedText() const
	{
		return FText::Format(LOCTEXT("ShowStoreEntitiesNotCreated", "Show entities loading does not create ({0})"), FText::AsNumber(Model.NumStoreEntitiesNotCreated()));
	}

	FText Editor::Viewer::SEntityMetaDataViewer::GetShowUnsavedPrefabChildrenText() const
	{
		return FText::Format(LOCTEXT("ShowUnsavedPrefabChildren", "Show prefab children the map does not save ({0})"), FText::AsNumber(Model.NumUnsavedPrefabChildren()));
	}

	void Editor::Viewer::SEntityMetaDataViewer::RefreshDetails()
	{
		RefreshGrid();
		DetailsBox->ClearChildren();
		DetailsStructs.Reset();
		DisplayedLines.Reset();
		DetailsMessages.Reset();

		// Reuses the views from the previous selection in order, so a column width the user dragged stays: a new view starts at the default
		int32 NumViewsUsed = 0;
		ON_SCOPE_EXIT
		{
			ReleaseDetails(NumViewsUsed);
		};

		auto AddLine = [this](const FText& Text)
		{
			DetailsMessages.Add(Text);
			DetailsBox->AddSlot()
			.AutoHeight()
			.Padding(4.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(Text)
				.AutoWrapText(true)
			];
		};

#if WITH_DEV_AUTOMATION_TESTS
		++NumDetailsRefreshesForTests;
#endif
		const Read::FResolvedEntityTree* Tree = GetResolvedTree();
		if (Tree == nullptr || SelectedPath.IsNull())
		{
			AddLine(LOCTEXT("NoSelection", "Select an entity to see its metadata."));
			return;
		}

		// The record through the selected item (its node's binding, or a store entity loading does not create's own id), never by path: a removed
		// child or a prefab child the map does not save has no record, even where a record of the store has the same path
		const FEntityMetaDataStore& Store = Tree->GetStore();
		const FItemPtr Item = GetSelectedItem();
		const FEntityMetaDataId Id = Item.IsValid() ? FEntityMetaDataTreeModel::GetStoreEntityId(*Tree, *Item) : FEntityMetaDataId();
		if (!Id.IsSet() || !Store.IsValid(Id))
		{
			if (Item.IsValid() && Item->bRemoved)
			{
				AddLine(FText::Format(LOCTEXT("RemovedEntity", "A child entity removed at {0}: loading does not create it, no package saves it."), FText::FromName(Item->RemovedAt)));
				return;
			}
			if (!Item.IsValid())
			{
				// Not listed: an option of the tree hides it (a prefab child the map does not save, a removed child), or it is gone
				AddLine(LOCTEXT("EntityNotInTree", "Not in the tree: hidden by the current options, or no longer in the store."));
				return;
			}
			AddLine(Item->bUnsavedPrefabChild ? LOCTEXT("UnsavedPrefabChild", "A child of a prefab's template that no package of this map saves: no record of its own in the store, loading creates it from the prefab, every value comes from its prefab levels (the grid).") : LOCTEXT("EntityGone", "The entity is no longer in the store."));
			return;
		}

		FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		auto MakeReadOnlyView = [this, &PropertyEditor, &NumViewsUsed](const TSharedRef<FStructOnScope>& Struct) -> TSharedRef<SWidget>
		{
			DetailsStructs.Add(Struct);
			if (DetailsViews.IsValidIndex(NumViewsUsed))
			{
				const TSharedPtr<IStructureDetailsView>& View = DetailsViews[NumViewsUsed++];
				View->SetStructureData(Struct);
				return View->GetWidget().ToSharedRef();
			}
			++NumViewsUsed;

			FDetailsViewArgs DetailsViewArgs;
			DetailsViewArgs.bAllowSearch = false;
			DetailsViewArgs.bHideSelectionTip = true;
			DetailsViewArgs.bShowOptions = false;
			DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
			// Metadata properties are bare UPROPERTY() with no Edit flags, which the details view hides by default
			DetailsViewArgs.bForceHiddenPropertyVisibility = true;
			const TSharedRef<IStructureDetailsView> View = PropertyEditor.CreateStructureDetailView(DetailsViewArgs, FStructureDetailsViewArgs(), nullptr);
			View->GetDetailsView()->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateLambda([]()
			{
				return false;
			}));
			if (Struct->GetStruct() == FEntityMetaDataViewerEntityInfo::StaticStruct())
			{
				View->GetDetailsView()->RegisterInstancedCustomPropertyLayout(FEntityMetaDataViewerEntityInfo::StaticStruct(), FOnGetDetailCustomizationInstance::CreateLambda([]()
				{
					return MakeShared<FEntityInfoCustomization>();
				}));
			}
			View->SetStructureData(Struct);

			DetailsViews.Add(View);
			return View->GetWidget().ToSharedRef();
		};

		const TSharedRef<FStructOnScope> InfoStruct = MakeShared<FStructOnScope>(FEntityMetaDataViewerEntityInfo::StaticStruct());
		FEntityMetaDataViewerEntityInfo& Info = *reinterpret_cast<FEntityMetaDataViewerEntityInfo*>(InfoStruct->GetStructMemory());
		const FTopLevelAssetPath& ClassPath = Store.GetClassPath(Id);
		Info.Entity = Item->Path.ToString();
		Info.Class = ClassPath.IsNull() ? GetClassText(ClassPath).ToString() : ClassPath.ToString();
		Info.Package = Store.GetPackageName(Id).ToString();
		Info.File = Store.GetPackageFilename(Id);
		DetailsBox->AddSlot()
		.AutoHeight()
		.Padding(2.0f)
		[
			MakeReadOnlyView(InfoStruct)
		];

		const TConstArrayView<FMetadataRef> Metadata = Store.GetMetadataRefs(Id);
		if (Metadata.IsEmpty())
		{
			AddLine(LOCTEXT("NoMetadata", "No metadata."));
			return;
		}

		for (const FMetadataRef& Ref : Metadata)
		{
			// The record is the grid's: each level's values and what each level wrote
			const UScriptStruct* SavedStruct = Store.GetMetadataStruct(Ref);
			const UScriptStruct* Struct = SavedStruct;
			const void* Memory = Store.GetMetadata(Ref);
			if (!Struct)
			{
				continue;
			}
			// Skipped before the unresolved object paths below: a saved record holds no hard object reference (its asset references are soft
			// paths, so that reading metadata loads no asset), so it never has one to show
			if (Struct == FEntityMetaDataSavedRecord::StaticStruct())
			{
				DisplayedLines.Add(
				{
					.Label = Struct->GetName(),
					.Value = FString(TEXT("shown in the grid")),
					.Tooltip = Struct->GetPathName(),
				});
				continue;
			}

			const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
			DisplayedLines.Add(
			{
				.Label = Struct->GetName(),
				.Tooltip = Struct->GetPathName(),
			});
			TArray<FDisplayLine> Lines;
			if (FViewerDisplays::Get().Describe({ .Store = Store, .Struct = *Struct, .Memory = Memory }, Lines))
			{
				// Decoded by the struct's display, instead of a details view of its raw fields
				Body->AddSlot()
				.AutoHeight()
				[
					MakeDisplayLinesWidget(Lines)
				];
				for (FDisplayLine& Line : Lines)
				{
					++Line.Depth;
					DisplayedLines.Add(MoveTemp(Line));
				}
			}
			else
			{
				const TSharedRef<FStructOnScope> Copy = MakeShared<FStructOnScope>(Struct);
				Struct->CopyScriptStruct(Copy->GetStructMemory(), Memory);
				Body->AddSlot()
				.AutoHeight()
				[
					MakeReadOnlyView(Copy)
				];
			}

			TArray<FSoftObjectPath> UnresolvedPaths;
			Store.GetUnresolvedObjectPaths(Id, SavedStruct, UnresolvedPaths);
			for (const FSoftObjectPath& UnresolvedPath : UnresolvedPaths)
			{
				Body->AddSlot()
				.AutoHeight()
				.Padding(4.0f, 2.0f)
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("UnresolvedPath", "Not in memory when read: {0}"), FText::FromString(UnresolvedPath.ToString())))
					.AutoWrapText(true)
				];
			}

			DetailsBox->AddSlot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SExpandableArea)
				.AreaTitle(FText::FromString(Struct->GetPathName()))
				.InitiallyCollapsed(false)
				.BodyContent()
				[
					Body
				]
			];
		}
	}

	TSharedRef<SWidget> Editor::Viewer::SEntityMetaDataViewer::MakeDisplayLinesWidget(TConstArrayView<FDisplayLine> InLines) const
	{
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (const FDisplayLine& Line : InLines)
		{
			const FText Tooltip = FText::FromString(Line.Tooltip);
			Box->AddSlot()
			.AutoHeight()
			.Padding(FMargin(4.0f + 16.0f * Line.Depth, 1.0f, 4.0f, 1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(0.4f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Line.Label))
					.ToolTipText(Tooltip)
					.Font(Line.Value.IsEmpty() ? FAppStyle::GetFontStyle("BoldFont") : FAppStyle::GetFontStyle("NormalFont"))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.6f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Line.Value))
					.ToolTipText(Tooltip.IsEmpty() ? FText::FromString(Line.Value) : Tooltip)
					.AutoWrapText(true)
				]
			];
		}
		return Box;
	}

	void Editor::Viewer::SEntityMetaDataViewer::ReleaseDetails(int32 NumViewsUsed)
	{
		for (int32 Index = NumViewsUsed; Index < DetailsViews.Num(); ++Index)
		{
			DetailsViews[Index]->SetStructureData(nullptr);
		}
	}

#if WITH_DEV_AUTOMATION_TESTS
	void Editor::Viewer::SEntityMetaDataViewer::SetTreeForTests(Read::FResolvedEntityTree* InTree)
	{
		// Unbound from the tree shown so far, then bound to the new one (Rebuild binds)
		Unbind();
		TreeForTests = InTree;
		Rebuild();
	}

	TSharedRef<SWidget> Editor::Viewer::SEntityMetaDataViewer::MakeRowCellForTests(const TSharedPtr<FEntityMetaDataTreeItem>& InItem, FName InColumnId)
	{
		const TSharedRef<SEntityMetaDataRow> Row = SNew(SEntityMetaDataRow, TreeView.ToSharedRef(), InItem);
		return Row->GenerateWidgetForColumn(InColumnId);
	}

	void Editor::Viewer::SEntityMetaDataViewer::SelectItemForTests(const TSharedPtr<FEntityMetaDataTreeItem>& InItem)
	{
		TreeView->SetSelection(InItem, ESelectInfo::Direct);
	}

	void Editor::Viewer::SEntityMetaDataViewer::NotifyStoreChangedForTests(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges)
	{
		OnStoreChanged(InStore, InChanges);
	}

	void Editor::Viewer::SEntityMetaDataViewer::ApplyStoreChangesForTests()
	{
		ApplyStoreChanges();
	}
#endif

	void Editor::Viewer::SEntityMetaDataViewer::SelectEntity(const FSoftObjectPath& InPath)
	{
		const FItemPtr Item = Model.FindItem(InPath);
		if (!Item)
		{
			return;
		}
		if (!Item->bPassesFilter)
		{
			SearchBox->SetText(FText::GetEmpty());
			OnFilterTextChanged(FText::GetEmpty());
		}
		for (FItemPtr Parent = Item->Parent.Pin(); Parent; Parent = Parent->Parent.Pin())
		{
			TreeView->SetItemExpansion(Parent, true);
		}
		TreeView->SetSelection(Item);
		TreeView->RequestScrollIntoView(Item);
	}

	TSharedRef<SWidget> Editor::Viewer::SEntityMetaDataViewer::MakeEventsPanel()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Events", "Events"))
					.Font(FAppStyle::GetFontStyle("BoldFont"))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SSearchBox)
					.HintText(LOCTEXT("EventSearchHint", "Filter events"))
					.OnTextChanged(this, &SEntityMetaDataViewer::OnEventFilterTextChanged)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("ClearEvents", "Clear"))
					.ToolTipText(LOCTEXT("ClearEventsTooltip", "Forget the recorded events"))
					.OnClicked(this, &SEntityMetaDataViewer::OnClearEventsClicked)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(this, &SEntityMetaDataViewer::GetEventsStatusText)
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(EventsView, STreeView<FEventItemPtr>)
				.TreeItemsSource(&EventItems)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SEntityMetaDataViewer::OnGenerateEventRow)
				.OnGetChildren(this, &SEntityMetaDataViewer::OnGetEventChildren)
				.OnSelectionChanged(this, &SEntityMetaDataViewer::OnEventSelectionChanged)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(ColumnTime)
					.DefaultLabel(LOCTEXT("ColumnTime", "Time"))
					.FillWidth(0.12f)
					+ SHeaderRow::Column(ColumnKind)
					.DefaultLabel(LOCTEXT("ColumnKind", "Event"))
					.FillWidth(0.13f)
					+ SHeaderRow::Column(ColumnDescription)
					.DefaultLabel(LOCTEXT("ColumnDescription", "Description"))
					.FillWidth(0.75f)
				)
			];
	}

	void Editor::Viewer::SEntityMetaDataViewer::RebuildEvents()
	{
		bEventsRebuildPending = false;
		if (!EventsView)
		{
			return;
		}

		// Items are rebuilt from the log; expanded events stay expanded, and the selected event or line stays selected
		TSet<FEventItemPtr> ExpandedItems;
		EventsView->GetExpandedItems(ExpandedItems);
		TSet<const FEntityMetaDataEvent*> ExpandedEvents;
		for (const FEventItemPtr& Item : ExpandedItems)
		{
			ExpandedEvents.Add(Item->Event.Get());
		}
		const TArray<FEventItemPtr> SelectedItems = EventsView->GetSelectedItems();
		const FEntityMetaDataEvent* SelectedEvent = SelectedItems.IsEmpty() ? nullptr : SelectedItems[0]->Event.Get();
		const int32 SelectedLineIndex = SelectedItems.IsEmpty() ? INDEX_NONE : SelectedItems[0]->LineIndex;
		FEventItemPtr NewSelection;

		EventItems.Reset();
		const TArray<TSharedRef<const FEntityMetaDataEvent>>& Events = FEntityMetaDataEventLog::Get().GetEvents();
		for (int32 EventIndex = Events.Num() - 1; EventIndex >= 0; --EventIndex)
		{
			const TSharedRef<const FEntityMetaDataEvent>& Event = Events[EventIndex];
			if (!EventMatches(*Event, EventFilterText))
			{
				continue;
			}

			const FEventItemPtr Item = MakeShared<FEventItem>();
			Item->Event = Event;
			for (int32 LineIndex = 0; LineIndex < Event->Lines.Num(); ++LineIndex)
			{
				const FEventItemPtr Line = MakeShared<FEventItem>();
				Line->Event = Event;
				Line->LineIndex = LineIndex;
				Item->Lines.Add(Line);
			}
			if (&Event.Get() == SelectedEvent)
			{
				NewSelection = Item->Lines.IsValidIndex(SelectedLineIndex) ? Item->Lines[SelectedLineIndex] : Item;
			}
			EventItems.Add(Item);
		}

		EventsView->ClearExpandedItems();
		for (const FEventItemPtr& Item : EventItems)
		{
			if (ExpandedEvents.Contains(Item->Event.Get()))
			{
				EventsView->SetItemExpansion(Item, true);
			}
		}
		if (NewSelection)
		{
			EventsView->SetSelection(NewSelection, ESelectInfo::Direct);
		}
		else
		{
			EventsView->ClearSelection();
		}
		EventsView->RequestTreeRefresh();
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnEventFilterTextChanged(const FText& InText)
	{
		EventFilterText = InText.ToString();
		RebuildEvents();
	}

	FReply Editor::Viewer::SEntityMetaDataViewer::OnClearEventsClicked()
	{
		FEntityMetaDataEventLog::Get().Clear();
		return FReply::Handled();
	}

	FText Editor::Viewer::SEntityMetaDataViewer::GetEventsStatusText() const
	{
		const int32 NumEvents = FEntityMetaDataEventLog::Get().GetEvents().Num();
		if (EventFilterText.IsEmpty())
		{
			return FText::Format(LOCTEXT("EventsStatus", "{0} events"), FText::AsNumber(NumEvents));
		}
		return FText::Format(LOCTEXT("EventsStatusFiltered", "{0} of {1} events"), FText::AsNumber(EventItems.Num()), FText::AsNumber(NumEvents));
	}

	TSharedRef<ITableRow> Editor::Viewer::SEntityMetaDataViewer::OnGenerateEventRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(SEntityMetaDataEventRow<FEventItem>, OwnerTable, Item);
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnGetEventChildren(FEventItemPtr Item, TArray<FEventItemPtr>& OutChildren)
	{
		OutChildren = Item->Lines;
	}

	void Editor::Viewer::SEntityMetaDataViewer::OnEventSelectionChanged(FEventItemPtr InItem, ESelectInfo::Type InSelectInfo)
	{
		// A line about an entity the user picks selects it in the tree; not a selection RebuildEvents restores
		if (InItem && InItem->LineIndex != INDEX_NONE && InSelectInfo != ESelectInfo::Direct)
		{
			const FSoftObjectPath& EntityPath = InItem->Event->Lines[InItem->LineIndex].EntityPath;
			if (!EntityPath.IsNull())
			{
				SelectEntity(EntityPath);
			}
		}
	}

	const FName Editor::Viewer::FEntityMetaDataViewerTab::TabId(TEXT("EntityMetaDataViewer"));

	/** The nomad tab has a single instance: the last one spawned, and its viewer. */
	static TWeakPtr<SDockTab> SpawnedTab;
	static TWeakPtr<SEntityMetaDataViewer> SpawnedViewer;

	/** Subscribed from Register to Unregister, so no delegate outlives the module, even with the tab open. */
	static FDelegateHandle ActiveTabChangedHandle;

	void Editor::Viewer::FEntityMetaDataViewerTab::Register()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		// Recording starts with the editor, so the tab shows what happened before it was opened
		FEntityMetaDataEventLog::Get().Start();

		// Activating the tab rebuilds it: rescans run from the console and class reads are not broadcast. Not OnTabActivated: it also
		// fires on each focus change inside the active tab, and a rebuild there destroys the widget being clicked, such as a details
		// view's column splitter mid-drag.
		ActiveTabChangedHandle = FGlobalTabmanager::Get()->OnActiveTabChanged_Subscribe(FOnActiveTabChanged::FDelegate::CreateLambda(
			[](TSharedPtr<SDockTab> PreviousTab, TSharedPtr<SDockTab> NewTab)
			{
				const TSharedPtr<SEntityMetaDataViewer> PinnedViewer = SpawnedViewer.Pin();
				if (PinnedViewer && NewTab && NewTab == SpawnedTab.Pin())
				{
					PinnedViewer->Rebuild();
				}
			}));

		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs& Args)
		{
			const TSharedRef<SEntityMetaDataViewer> Viewer = SNew(SEntityMetaDataViewer);

			const TSharedRef<SDockTab> Tab = SNew(SDockTab)
				.TabRole(ETabRole::NomadTab)
				[
					Viewer
				];

			SpawnedTab = Tab;
			SpawnedViewer = Viewer;
			return Tab;
		}))
		.SetDisplayName(LOCTEXT("TabTitle", "Entity Metadata"))
		.SetTooltipText(LOCTEXT("TabTooltip", "The entity metadata the editor world holds, read from package headers without loading the entities."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassViewer.TabIcon"));
	}

	void Editor::Viewer::FEntityMetaDataViewerTab::Unregister()
	{
		FEntityMetaDataEventLog::Get().Stop();
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->OnActiveTabChanged_Unsubscribe(ActiveTabChangedHandle);
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
		}
		ActiveTabChangedHandle.Reset();
		SpawnedTab.Reset();
		SpawnedViewer.Reset();
	}

	TSharedPtr<Editor::Viewer::SEntityMetaDataViewer> Editor::Viewer::FEntityMetaDataViewerTab::FindViewer()
	{
		return SpawnedTab.IsValid() ? SpawnedViewer.Pin() : nullptr;
	}
}

#undef LOCTEXT_NAMESPACE
