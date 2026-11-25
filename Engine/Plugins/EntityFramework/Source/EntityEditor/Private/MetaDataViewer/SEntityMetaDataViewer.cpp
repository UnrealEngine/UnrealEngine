// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "EntityMetaDataPackageScan.h"
#include "EntityWorldMetaData.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "IDetailCustomization.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "MetaDataViewer/EntityMetaDataViewerEntityInfo.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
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

namespace UE::EntityMetaData::Editor
{
	namespace Private
	{
		static const FName ColumnName(TEXT("Name"));
		static const FName ColumnClass(TEXT("Class"));
		static const FName ColumnPackage(TEXT("Package"));
		static const FName ColumnFlags(TEXT("Flags"));
		static const FName ColumnMetadata(TEXT("Metadata"));

		static FText GetFlagsText(const FEntityMetaDataTreeItem& Item)
		{
			TArray<FString> Flags;
			if (Item.bExternalPackage)
			{
				Flags.Add(TEXT("External"));
			}
			if (Item.bHasExternalChildren)
			{
				Flags.Add(TEXT("External children"));
			}
			if (Item.bGatheredLive)
			{
				Flags.Add(TEXT("Gathered live"));
			}
			return FText::FromString(FString::Join(Flags, TEXT(", ")));
		}

		static FText GetClassText(const FTopLevelAssetPath& ClassPath)
		{
			return ClassPath.IsNull() ? LOCTEXT("UnknownClass", "<unknown>") : FText::FromName(ClassPath.GetAssetName());
		}

		static UWorld* GetEditorWorld()
		{
			return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		}

		/** Shows FEntityMetaDataViewerEntityInfo's paths as wrapping text: the default string value box caps its width and truncates them. */
		class FEntityInfoCustomization : public IDetailCustomization
		{
		public:
			virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
			{
				IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Entity"));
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

			void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, const TSharedPtr<FEntityMetaDataTreeItem>& InItem)
			{
				Item = InItem;
				FSuperRowType::Construct(FSuperRowType::FArguments(), OwnerTable);
			}

			virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnId) override
			{
				if (ColumnId == ColumnName)
				{
					return SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SExpanderArrow, SharedThis(this))
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(FText::FromName(Item->Name))
							.ToolTipText(FText::FromString(Item->Path.ToString()))
						];
				}
				if (ColumnId == ColumnClass)
				{
					return SNew(STextBlock)
						.Text(GetClassText(Item->ClassPath))
						.ToolTipText(FText::FromString(Item->ClassPath.ToString()));
				}
				if (ColumnId == ColumnPackage)
				{
					return SNew(STextBlock)
						.Text(FText::FromName(Item->PackageName))
						.ToolTipText(FText::FromName(Item->PackageName));
				}
				if (ColumnId == ColumnFlags)
				{
					return SNew(STextBlock).Text(GetFlagsText(*Item));
				}
				if (ColumnId == ColumnMetadata)
				{
					return SNew(STextBlock).Text(FText::AsNumber(Item->NumMetadataStructs));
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

			void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, const TSharedPtr<ItemType>& InItem)
			{
				Item = InItem;
				FSuper::Construct(typename FSuper::FArguments(), OwnerTable);
			}

			virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnId) override
			{
				const FEntityMetaDataEvent& Event = *Item->Event;
				const bool bIsLine = Item->LineIndex != INDEX_NONE;
				if (ColumnId == ColumnTime)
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
				if (ColumnId == ColumnKind)
				{
					return SNew(STextBlock).Text(bIsLine ? FText::GetEmpty() : FText::FromString(LexToString(Event.Kind)));
				}
				if (ColumnId == ColumnDescription)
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

		static bool EventMatches(const FEntityMetaDataEvent& Event, const FString& FilterText)
		{
			if (FilterText.IsEmpty() || Event.Summary.Contains(FilterText) || FString(LexToString(Event.Kind)).Contains(FilterText))
			{
				return true;
			}
			return Event.Lines.ContainsByPredicate([&FilterText](const FEntityMetaDataEventLine& Line)
			{
				return Line.Text.Contains(FilterText);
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
	}

	void SEntityMetaDataViewer::Construct(const FArguments& InArgs)
	{
		MapChangeHandle = FEditorDelegates::MapChange.AddSP(this, &SEntityMetaDataViewer::OnMapChange);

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
		Rebuild();
		RebuildEvents();
	}

	TSharedRef<SWidget> SEntityMetaDataViewer::MakeStorePanel()
	{
		return SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			+ SSplitter::Slot()
			.Value(0.65f)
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
					+ SHeaderRow::Column(Private::ColumnName)
					.DefaultLabel(LOCTEXT("ColumnName", "Entity"))
					.FillWidth(0.3f)
					+ SHeaderRow::Column(Private::ColumnClass)
					.DefaultLabel(LOCTEXT("ColumnClass", "Class"))
					.FillWidth(0.2f)
					+ SHeaderRow::Column(Private::ColumnPackage)
					.DefaultLabel(LOCTEXT("ColumnPackage", "Package"))
					.FillWidth(0.3f)
					+ SHeaderRow::Column(Private::ColumnFlags)
					.DefaultLabel(LOCTEXT("ColumnFlags", "Flags"))
					.FillWidth(0.15f)
					+ SHeaderRow::Column(Private::ColumnMetadata)
					.DefaultLabel(LOCTEXT("ColumnMetadata", "Metadata"))
					.FillWidth(0.05f)
				)
			]
			+ SSplitter::Slot()
			.Value(0.35f)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					DetailsBox.ToSharedRef()
				]
			];
	}

	SEntityMetaDataViewer::~SEntityMetaDataViewer()
	{
		Unbind();
		FEditorDelegates::MapChange.Remove(MapChangeHandle);
		FEntityMetaDataEventLog::Get().OnEventsChanged().Remove(EventsChangedHandle);
		FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	}

	void SEntityMetaDataViewer::AddReferencedObjects(FReferenceCollector& Collector)
	{
		for (const TSharedPtr<FStructOnScope>& Struct : DetailsStructs)
		{
			if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(Struct->GetStruct()))
			{
				Collector.AddPropertyReferencesWithStructARO(ScriptStruct, Struct->GetStructMemory());
			}
		}
	}

	FString SEntityMetaDataViewer::GetReferencerName() const
	{
		return TEXT("UE::EntityMetaData::Editor::SEntityMetaDataViewer");
	}

	void SEntityMetaDataViewer::Rebuild()
	{
		bTreeRebuildPending = false;
		Bind();

		TSet<FItemPtr> ExpandedItems;
		TreeView->GetExpandedItems(ExpandedItems);
		TSet<FSoftObjectPath> ExpandedPaths;
		for (const FItemPtr& Item : ExpandedItems)
		{
			ExpandedPaths.Add(Item->Path);
		}

		if (const UEntityWorldMetaData* Subsystem = WorldMetaData.Get())
		{
			Model.Rebuild(Subsystem->GetStore());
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
		if (!Model.GetFilterText().IsEmpty())
		{
			ExpandAll(Model.GetFilteredRoots());
		}
		TreeView->RequestTreeRefresh();

		{
			TGuardValue<bool> RestoringSelection(bRestoringSelection, true);
			if (const FItemPtr Selected = Model.FindItem(SelectedPath))
			{
				TreeView->SetSelection(Selected, ESelectInfo::Direct);
			}
			else
			{
				TreeView->ClearSelection();
			}
		}
		RefreshDetails();
	}

	void SEntityMetaDataViewer::Bind()
	{
		// The subsystems may have been created since the log started: a test turning SceneGraph.EntityMetaData.Enabled on
		FEntityMetaDataEventLog::Get().Rebind();

		UEntityWorldMetaData* Current = UEntityWorldMetaData::Get(Private::GetEditorWorld());
		if (Current == WorldMetaData.Get() && (!Current || StoreChangedHandle.IsValid()))
		{
			return;
		}

		Unbind();
		WorldMetaData = Current;
		if (Current)
		{
			StoreChangedHandle = Current->OnStoreChanged().AddSP(this, &SEntityMetaDataViewer::OnStoreChanged);
			// A store rebuilt without the viewer asking (a world renamed) names other records: the tree is built again
			Current->OnStoreRebuilt().AddSPLambda(this, [this](const FEntityMetaDataStore& InStore) { RequestDeferredRebuild(/*bTree*/ true, /*bEvents*/ false); });
		}
	}

	void SEntityMetaDataViewer::Unbind()
	{
		if (UEntityWorldMetaData* Subsystem = WorldMetaData.Get())
		{
			Subsystem->OnStoreChanged().Remove(StoreChangedHandle);
			Subsystem->OnStoreRebuilt().RemoveAll(this);
		}
		StoreChangedHandle.Reset();
		WorldMetaData.Reset();
	}

	void SEntityMetaDataViewer::OnMapChange(uint32 MapChangeFlags)
	{
		// The other flags come with a map teardown or rebuild, which OnWorldCleanup and the store's notifications cover
		if ((MapChangeFlags & MapChangeEventFlags::NewMap) != 0)
		{
			Rebuild();
		}
	}

	void SEntityMetaDataViewer::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
	{
		// The world's subsystems are still initialized: OnWorldCleanup is broadcast before they are
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		if (!Subsystem || Subsystem->GetWorld() != World)
		{
			return;
		}

		// Before the garbage collection that checks the world is gone: the details' copies must not keep its objects alive
		Unbind();
		Model.Reset();
		TreeView->RequestTreeRefresh();
		RefreshDetails();
	}

	void SEntityMetaDataViewer::OnStoreChanged(const FEntityMetaDataStore& Store, const FEntityMetaDataChanges& Changes)
	{
		RequestDeferredRebuild(/*bTree*/ true, /*bEvents*/ false);
	}

	void SEntityMetaDataViewer::OnEventsChanged()
	{
		RequestDeferredRebuild(/*bTree*/ false, /*bEvents*/ true);
	}

	void SEntityMetaDataViewer::RequestDeferredRebuild(bool bTree, bool bEvents)
	{
		bTreeRebuildPending |= bTree;
		bEventsRebuildPending |= bEvents;
		if (!DeferredRebuildTimer.IsValid())
		{
			DeferredRebuildTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SEntityMetaDataViewer::OnDeferredRebuild));
		}
	}

	EActiveTimerReturnType SEntityMetaDataViewer::OnDeferredRebuild(double InCurrentTime, float InDeltaTime)
	{
		DeferredRebuildTimer.Reset();
		if (bTreeRebuildPending)
		{
			Rebuild();
		}
		if (bEventsRebuildPending)
		{
			RebuildEvents();
		}
		return EActiveTimerReturnType::Stop;
	}

	void SEntityMetaDataViewer::OnFilterTextChanged(const FText& Text)
	{
		Model.SetFilterText(Text.ToString());
		if (!Model.GetFilterText().IsEmpty())
		{
			ExpandAll(Model.GetFilteredRoots());
		}
		TreeView->RequestTreeRefresh();
	}

	FReply SEntityMetaDataViewer::OnRefreshClicked()
	{
		Bind();
		if (UEntityWorldMetaData* Subsystem = WorldMetaData.Get())
		{
			// The event log records the rebuild itself (OnStoreRebuilt)
			Subsystem->Refresh();
		}
		Rebuild();
		return FReply::Handled();
	}

	FReply SEntityMetaDataViewer::OnDumpClicked()
	{
		if (UWorld* World = Private::GetEditorWorld(); World && GEngine)
		{
			GEngine->Exec(World, TEXT("SceneGraph.EntityMetaData.Dump"));
		}
		return FReply::Handled();
	}

	FText SEntityMetaDataViewer::GetStatusText() const
	{
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		if (!Subsystem)
		{
			if (!UE::EntityMetaData::IsEnabled())
			{
				return LOCTEXT("MetaDataDisabled", "Entity metadata is off: set SceneGraph.EntityMetaData.Enabled=1 in the [ConsoleVariables] of an ini, then restart the editor");
			}
			return LOCTEXT("NoMetaData", "No entity metadata for the editor world");
		}

		const FEntityMetaDataStore& Store = Subsystem->GetStore();
		if (Model.GetFilterText().IsEmpty())
		{
			return FText::Format(LOCTEXT("Status", "{0} entities, {1} roots"), FText::AsNumber(Store.Num()), FText::AsNumber(Store.NumRoots()));
		}
		return FText::Format(LOCTEXT("StatusFiltered", "{0} entities, {1} roots, {2} shown"), FText::AsNumber(Store.Num()),
			FText::AsNumber(Store.NumRoots()), FText::AsNumber(Model.NumFiltered()));
	}

	TSharedRef<ITableRow> SEntityMetaDataViewer::OnGenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(Private::SEntityMetaDataRow, OwnerTable, Item);
	}

	void SEntityMetaDataViewer::OnGetChildren(FItemPtr Item, TArray<FItemPtr>& OutChildren)
	{
		OutChildren = Item->FilteredChildren;
	}

	void SEntityMetaDataViewer::OnSelectionChanged(FItemPtr Item, ESelectInfo::Type SelectInfo)
	{
		if (bRestoringSelection)
		{
			return;
		}
		SelectedPath = Item ? Item->Path : FSoftObjectPath();
		RefreshDetails();
	}

	TSharedPtr<SWidget> SEntityMetaDataViewer::OnContextMenuOpening()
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

	void SEntityMetaDataViewer::ExpandAll(const TArray<FItemPtr>& Items)
	{
		for (const FItemPtr& Item : Items)
		{
			TreeView->SetItemExpansion(Item, true);
			ExpandAll(Item->FilteredChildren);
		}
	}

	void SEntityMetaDataViewer::CopyToClipboard(FString Text) const
	{
		FPlatformApplicationMisc::ClipboardCopy(*Text);
	}

	void SEntityMetaDataViewer::BrowseToPackage(FName PackageName) const
	{
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByPackageName(PackageName, Assets, /*bIncludeOnlyOnDiskAssets*/ true);
		if (!Assets.IsEmpty())
		{
			FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
			ContentBrowser.Get().SyncBrowserToAssets(Assets);
		}
	}

	void SEntityMetaDataViewer::RefreshDetails()
	{
		DetailsBox->ClearChildren();
		DetailsStructs.Reset();

		// Reuses the views from the previous selection in order, so a column width the user dragged stays: a new view starts at the default
		int32 NumViewsUsed = 0;
		ON_SCOPE_EXIT
		{
			ReleaseDetails(NumViewsUsed);
		};

		auto AddLine = [this](const FText& Text)
		{
			DetailsBox->AddSlot()
			.AutoHeight()
			.Padding(4.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(Text)
				.AutoWrapText(true)
			];
		};

		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		if (!Subsystem || SelectedPath.IsNull())
		{
			AddLine(LOCTEXT("NoSelection", "Select an entity to see its metadata."));
			return;
		}

		const FEntityMetaDataStore& Store = Subsystem->GetStore();
		const FEntityMetaDataId Id = Store.FindEntity(SelectedPath);
		if (!Id.IsSet())
		{
			AddLine(LOCTEXT("EntityGone", "The entity is no longer in the store."));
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
					return MakeShared<Private::FEntityInfoCustomization>();
				}));
			}
			View->SetStructureData(Struct);

			DetailsViews.Add(View);
			return View->GetWidget().ToSharedRef();
		};

		const TSharedRef<FStructOnScope> InfoStruct = MakeShared<FStructOnScope>(FEntityMetaDataViewerEntityInfo::StaticStruct());
		FEntityMetaDataViewerEntityInfo& Info = *reinterpret_cast<FEntityMetaDataViewerEntityInfo*>(InfoStruct->GetStructMemory());
		const FTopLevelAssetPath& ClassPath = Store.GetClassPath(Id);
		Info.Entity = SelectedPath.ToString();
		Info.Class = ClassPath.IsNull() ? Private::GetClassText(ClassPath).ToString() : ClassPath.ToString();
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
			const UScriptStruct* Struct = Store.GetMetadataStruct(Ref);
			const void* Memory = Store.GetMetadata(Ref);
			if (!Struct || !Memory)
			{
				continue;
			}

			const TSharedRef<FStructOnScope> Copy = MakeShared<FStructOnScope>(Struct);
			Struct->CopyScriptStruct(Copy->GetStructMemory(), Memory);

			const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					MakeReadOnlyView(Copy)
				];

			TArray<FSoftObjectPath> UnresolvedPaths;
			Store.GetUnresolvedObjectPaths(Id, Struct, UnresolvedPaths);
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

	void SEntityMetaDataViewer::ReleaseDetails(int32 NumViewsUsed)
	{
		for (int32 Index = NumViewsUsed; Index < DetailsViews.Num(); ++Index)
		{
			DetailsViews[Index]->SetStructureData(nullptr);
		}
	}

	void SEntityMetaDataViewer::SelectEntity(const FSoftObjectPath& Path)
	{
		const FItemPtr Item = Model.FindItem(Path);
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

	TSharedRef<SWidget> SEntityMetaDataViewer::MakeEventsPanel()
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
					+ SHeaderRow::Column(Private::ColumnTime)
					.DefaultLabel(LOCTEXT("ColumnTime", "Time"))
					.FillWidth(0.12f)
					+ SHeaderRow::Column(Private::ColumnKind)
					.DefaultLabel(LOCTEXT("ColumnKind", "Event"))
					.FillWidth(0.13f)
					+ SHeaderRow::Column(Private::ColumnDescription)
					.DefaultLabel(LOCTEXT("ColumnDescription", "Description"))
					.FillWidth(0.75f)
				)
			];
	}

	void SEntityMetaDataViewer::RebuildEvents()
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
			if (!Private::EventMatches(*Event, EventFilterText))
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

	void SEntityMetaDataViewer::OnEventFilterTextChanged(const FText& Text)
	{
		EventFilterText = Text.ToString();
		RebuildEvents();
	}

	FReply SEntityMetaDataViewer::OnClearEventsClicked()
	{
		FEntityMetaDataEventLog::Get().Clear();
		return FReply::Handled();
	}

	FText SEntityMetaDataViewer::GetEventsStatusText() const
	{
		const int32 NumEvents = FEntityMetaDataEventLog::Get().GetEvents().Num();
		if (EventFilterText.IsEmpty())
		{
			return FText::Format(LOCTEXT("EventsStatus", "{0} events"), FText::AsNumber(NumEvents));
		}
		return FText::Format(LOCTEXT("EventsStatusFiltered", "{0} of {1} events"), FText::AsNumber(EventItems.Num()), FText::AsNumber(NumEvents));
	}

	TSharedRef<ITableRow> SEntityMetaDataViewer::OnGenerateEventRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(Private::SEntityMetaDataEventRow<FEventItem>, OwnerTable, Item);
	}

	void SEntityMetaDataViewer::OnGetEventChildren(FEventItemPtr Item, TArray<FEventItemPtr>& OutChildren)
	{
		OutChildren = Item->Lines;
	}

	void SEntityMetaDataViewer::OnEventSelectionChanged(FEventItemPtr Item, ESelectInfo::Type SelectInfo)
	{
		// A line about an entity the user picks selects it in the tree; not a selection RebuildEvents restores
		if (Item && Item->LineIndex != INDEX_NONE && SelectInfo != ESelectInfo::Direct)
		{
			const FSoftObjectPath& EntityPath = Item->Event->Lines[Item->LineIndex].EntityPath;
			if (!EntityPath.IsNull())
			{
				SelectEntity(EntityPath);
			}
		}
	}

	const FName FEntityMetaDataViewerTab::TabId(TEXT("EntityMetaDataViewer"));

	namespace Private
	{
		/** The nomad tab has a single instance: the last one spawned, and its viewer. */
		static TWeakPtr<SDockTab> SpawnedTab;
		static TWeakPtr<SEntityMetaDataViewer> SpawnedViewer;

		/** Subscribed from Register to Unregister, so no delegate outlives the module, even with the tab open. */
		static FDelegateHandle ActiveTabChangedHandle;
	}

	void FEntityMetaDataViewerTab::Register()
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
		Private::ActiveTabChangedHandle = FGlobalTabmanager::Get()->OnActiveTabChanged_Subscribe(FOnActiveTabChanged::FDelegate::CreateLambda(
			[](TSharedPtr<SDockTab> PreviousTab, TSharedPtr<SDockTab> NewTab)
			{
				const TSharedPtr<SEntityMetaDataViewer> PinnedViewer = Private::SpawnedViewer.Pin();
				if (PinnedViewer && NewTab && NewTab == Private::SpawnedTab.Pin())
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

			Private::SpawnedTab = Tab;
			Private::SpawnedViewer = Viewer;
			return Tab;
		}))
		.SetDisplayName(LOCTEXT("TabTitle", "Entity Metadata"))
		.SetTooltipText(LOCTEXT("TabTooltip", "The entity metadata the editor world holds, read from package headers without loading the entities."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassViewer.TabIcon"));
	}

	void FEntityMetaDataViewerTab::Unregister()
	{
		FEntityMetaDataEventLog::Get().Stop();
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->OnActiveTabChanged_Unsubscribe(Private::ActiveTabChangedHandle);
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
		}
		Private::ActiveTabChangedHandle.Reset();
		Private::SpawnedTab.Reset();
		Private::SpawnedViewer.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
