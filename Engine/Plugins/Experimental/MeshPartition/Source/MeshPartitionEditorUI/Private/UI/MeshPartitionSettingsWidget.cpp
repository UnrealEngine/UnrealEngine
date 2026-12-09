// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionSettingsWidget.h"

#include "UI/MeshPartitionLayerVisibilityWidget.h"
#include "Columns/LayerOutlinerColumns.h"
#include "MeshPartitionTedsFactory.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartition.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionOutlinerHierarchy.h"
#include "MeshPartitionOutlinerPriority.h"
#include "MeshPartitionEditorUIStyle.h"

#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/Input/SButton.h"
#include "TedsRowViewNode.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "DataStorage/Features.h"
#include "Compatibility/SceneOutlinerTedsBridge.h"

#include "MeshPartitionDefinition.h"

#include "Widgets/Layout/SScaleBox.h"

#include "Algo/Compare.h"

#include "SceneOutlinerPublicTypes.h"
#include "WorkspaceMenuStructureModule.h"
#include "WorkspaceMenuStructure.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "FileHelpers.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlWindowsModule.h"
#include "RevisionControlStyle/RevisionControlStyle.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
#include "SourceControlWindows.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"

#include "TedsHierarchyNode.h"
#include "TedsRowArrayNode.h"
#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowMergeNode.h"

#include "Modules/ModuleManager.h"

#include "TedsOutliner/Public/Compatibility/SceneOutlinerTedsBridge.h"
#include "TedsOutliner/Public/Compatibility/SceneOutlinerRowHandleColumn.h"
#include "TedsOutliner/Public/TedsOutlinerImpl.h"
#include "TedsOutliner/Public/TedsOutlinerMode.h"
#include "TedsOutlinerItem.h"
#include "TedsOutlinerFilter.h"

#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"

#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "LevelEditor.h"

#include "PropertyEditorModule.h"

#include "Editor/EditorEngine.h"
#include "ScopedTransaction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Styling/ToolBarStyle.h"

#include "Selection.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Columns/TedsOutlinerColumns.h"
#include "MeshPartitionModifierReorderDropHandler.h"
#include "Columns/SlateDelegateColumns.h"

#define LOCTEXT_NAMESPACE "MegaMeshSettingsWidget"

static FAutoConsoleVariable CVarMeshPartitionOutlinerEnableTedsHierarchyWidget(
	TEXT("MeshPartitionOutliner.EnableTedsHierarchyWidget"),
	true,
	TEXT("Enables new Teds Hierarchy Widget instead of the Teds Outliner Widget in the Mesh Partition Outliner"),
	ECVF_Default
);

static FAutoConsoleVariable CVarMeshPartitionOutlinerSelectOwningActor(
	TEXT("MeshPartitionOutliner.SelectOwningActor"),
	false,
	TEXT("When true, clicking a modifier row in the Mesh Partition Outliner selects the modifier's owning actor in the level. When false, it selects the modifier component. Saved as the Editor Preferences > Plugins > Mesh Partition Outliner setting."),
	ECVF_Default
);

#if WITH_EDITOR
void UFilterSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	OnModified.Broadcast(this, PropertyChangedEvent.Property);
}
#endif

namespace UE::MeshPartition
{



SLATE_IMPLEMENT_WIDGET(SMegaMeshSettingsWidget)
void SMegaMeshSettingsWidget::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{

}

SMegaMeshSettingsWidget::SMegaMeshSettingsWidget()
{
	USelection::SelectionChangedEvent.AddRaw(this, &SMegaMeshSettingsWidget::OnLevelSelectionChanged);
	USelection::SelectObjectEvent.AddRaw(this, &SMegaMeshSettingsWidget::OnLevelSelectionChanged);
}

SMegaMeshSettingsWidget::~SMegaMeshSettingsWidget()
{
	USelection::SelectionChangedEvent.RemoveAll(this);
	USelection::SelectObjectEvent.RemoveAll(this);
}

namespace SMegaMeshSettingsWidgetLocals
{
	using namespace OutlinerPriority;

	TSharedRef<IDetailsView> MakeDetailsView()
	{
		FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ENameAreaSettings::ObjectsUseNameArea;
		DetailsViewArgs.bShowObjectLabel = true;
		DetailsViewArgs.bAllowSearch = true;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.bShowCustomFilterOption = true;
		DetailsViewArgs.bShowSectionSelector = false;
		DetailsViewArgs.bAllowFavoriteSystem = true;
		DetailsViewArgs.bAllowMultipleTopLevelObjects = false;
		DetailsViewArgs.bShowPropertyMatrixButton = true;
		DetailsViewArgs.bShowOptions = false;
		DetailsViewArgs.bUpdatesFromSelection = false;
		DetailsViewArgs.InitialSections.Add(FName(TEXT("MeshPartition")));
		

		TSharedRef<IDetailsView> DetailsView = PropertyEditor.CreateDetailView(DetailsViewArgs);
		
		return DetailsView;
	}

	TSharedRef<IDetailsView> MakeFilterDetailsView()
	{
		FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ENameAreaSettings::HideNameArea;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bShowCustomFilterOption = false;
		DetailsViewArgs.bShowSectionSelector = false;
		DetailsViewArgs.bAllowFavoriteSystem = false;
		DetailsViewArgs.bAllowMultipleTopLevelObjects = false;
		DetailsViewArgs.bShowPropertyMatrixButton = false;
		DetailsViewArgs.bShowOptions = false;
		DetailsViewArgs.bUpdatesFromSelection = false;		


		TSharedRef<IDetailsView> DetailsView = PropertyEditor.CreateDetailView(DetailsViewArgs);

		return DetailsView;
	}

	/** @return The loaded cluster actor for a cluster row, the modifier for a modifier row, otherwise null. */
	UObject* GetModifierOrClusterFromRow(const Editor::DataStorage::ICoreProvider& Storage, const Editor::DataStorage::RowHandle Row)
	{
		if (OutlinerHierarchy::IsClusterRow(Storage, Row))
		{
			return OutlinerHierarchy::GetLoadedCluster(Storage, Row);
		}

		const FTypedElementUObjectColumn* const RawObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(Row);
		return RawObjectColumn ? Cast<UActorComponent>(RawObjectColumn->Object.Get()) : nullptr;
	}

	UObject* GetModifierOrClusterFromOutlinerItem(ISceneOutlinerTreeItem& TreeItemRef)
	{
		using namespace Editor::Outliner;
		using namespace Editor::DataStorage;

		if (FTedsOutlinerTreeItem* TEDSItem = TreeItemRef.CastTo<FTedsOutlinerTreeItem>())
		{
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (TEDSItem->IsValid() && Storage)
			{
				return GetModifierOrClusterFromRow(*Storage, TEDSItem->GetRowHandle());
			}
		}

		return nullptr;
	}

	/** @return The actor to select in the level for an outliner object: a cluster actor, or a modifier's owner. */
	AActor* GetActorToSelect(UObject* Object)
	{
		const UActorComponent* const Component = Cast<UActorComponent>(Object);
		return Component ? Component->GetOwner() : Cast<AActor>(Object);
	}

	void SelectModifierOrCluster(UObject* Object, bool bSelect, bool bNotify)
	{
		if (!CVarMeshPartitionOutlinerSelectOwningActor->GetBool())
		{
			if (UActorComponent* const Component = Cast<UActorComponent>(Object))
			{
				GEditor->SelectComponent(Component, bSelect, bNotify);
				return;
			}
		}

		if (AActor* const Actor = GetActorToSelect(Object))
		{
			GEditor->SelectActor(Actor, bSelect, bNotify);
		}
	}

	struct FLevelSelection
	{
		TArray<UModifierComponent*> Modifiers;
		TArray<AActor*> Actors;
	};

	FLevelSelection GatherLevelSelection()
	{
		FLevelSelection Selection;

		GEditor->GetSelectedComponents()->GetSelectedObjects<UModifierComponent>(Selection.Modifiers);
		GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Selection.Actors);

		return Selection;
	}

	/**
	 * @return True when the level selection is exactly the actors the viewer's selected rows map to.
	 * Rows then already reflect the level selection, and resyncing would widen one row to all modifiers on its actor.
	 */
	bool LevelSelectionMatchesSelectedRows(const Editor::DataStorage::ICoreProvider& Storage,
		const Editor::DataStorage::STedsCompositeHierarchyViewer& Viewer, const FLevelSelection& LevelSelection)
	{
		using namespace Editor::DataStorage;

		if (!CVarMeshPartitionOutlinerSelectOwningActor->GetBool() || !LevelSelection.Modifiers.IsEmpty())
		{
			return false;
		}

		TSet<const AActor*> RowActors;
		Viewer.ForEachSelectedRow([&Storage, &RowActors](const RowHandle Row)
			{
				if (const AActor* const Actor = GetActorToSelect(GetModifierOrClusterFromRow(Storage, Row)))
				{
					RowActors.Add(Actor);
				}
			});

		if (RowActors.IsEmpty() || RowActors.Num() != LevelSelection.Actors.Num())
		{
			return false;
		}

		for (const AActor* const Actor : LevelSelection.Actors)
		{
			if (!RowActors.Contains(Actor))
			{
				return false;
			}
		}

		return true;
	}

	FText GenerateDefinitionPathString(UMeshPartitionDefinition* Definition)
	{
		if (Definition)
		{
			FString Path = Definition->GetPathName();
			TArray<FString> PathParts;
			Path.ParseIntoArray(PathParts, TEXT("/"));
			FString TruncatedPath = "..";
			for (int Index = FMath::Max(0, PathParts.Num() - 2); Index < PathParts.Num(); Index++)
			{
				if (Index == PathParts.Num() - 1)
				{
					FString AssetName;
					PathParts[Index].Split(".", &AssetName, nullptr);
					TruncatedPath.PathAppend(*AssetName, AssetName.Len());
				}
				else
				{
					TruncatedPath.PathAppend(*PathParts[Index], PathParts[Index].Len());
				}
			}
			return FText::FromString(TruncatedPath);
		}
		else
		{
			return LOCTEXT("MegaMeshSettingsWidget_NoDefinition", "No Definition Assigned");
		}
	}

	void ShowNotification(const FText& InMessage, float InExpireDuration)
	{
		FNotificationInfo Info(InMessage);
		Info.ExpireDuration = InExpireDuration;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	/** A child of one grouping row */
	struct FChildPriority
	{
		double SubPriority = 0.0;
		// Target sub-priority after renormalization
		double NewSubPriority = 0.0;
		// Index into an Entries array (see FPlannedGroup below)
		int32 EntryIndex = INDEX_NONE;
	};

	/** Bookkeeping for rows under a single grouping row */
	struct FPlannedGroup
	{
		/** The rows being renormalized */
		TConstArrayView<FPriorityEntry> Entries;
		/** Every child of the grouping row, with EntryIndex indexing into the Entries array for the renormalized subset */
		TArray<FChildPriority> Children;
	};

	/** @return Every child of InGroupRow in table order, with InEntries' rows marked. */
	TArray<FChildPriority> CollectChildPriorities(const Editor::DataStorage::ICoreProvider& InDataStorage,
		Editor::DataStorage::RowHandle InGroupRow, TConstArrayView<FPriorityEntry> InEntries)
	{
		using namespace Editor::DataStorage;

		TMap<RowHandle, int32> EntryIndexByRow;
		EntryIndexByRow.Reserve(InEntries.Num());
		for (int32 Index = 0; Index < InEntries.Num(); ++Index)
		{
			EntryIndexByRow.Add(InEntries[Index].Row, Index);
		}

		const TArray<FSortableRow> Children = CollectOrderedChildren(InDataStorage, InGroupRow);

		TArray<FChildPriority> ChildPriorities;
		ChildPriorities.Reserve(Children.Num());
		for (const FSortableRow& Child : Children)
		{
			const int32* EntryIndex = EntryIndexByRow.Find(Child.Row);
			ChildPriorities.Add({ .SubPriority = Child.SubPriority, .EntryIndex = EntryIndex ? *EntryIndex : INDEX_NONE });
		}

		return ChildPriorities;
	}

	/**
	 * Compute each marked child's new sub-priority.
	 * Runs of marked children are spaced evenly between the unmarked neighbors. A group with no unmarked children is spaced over Num-1 to 0.
	 *
	 * @param InOutChildren A group to normalize, in sorted (descending priority) order
	 * @return False when a gap is too narrow for the rows that fall inside it.
	 */
	bool ComputeRenormalizedPriorities(TArrayView<FChildPriority> InOutChildren)
	{
		int32 ChildIndex = 0;
		while (ChildIndex < InOutChildren.Num())
		{
			if (InOutChildren[ChildIndex].EntryIndex == INDEX_NONE)
			{
				++ChildIndex;
				continue;
			}

			int32 RunEnd = ChildIndex;
			while (RunEnd + 1 < InOutChildren.Num() && InOutChildren[RunEnd + 1].EntryIndex != INDEX_NONE)
			{
				++RunEnd;
			}

			const int32 RunCount = RunEnd - ChildIndex + 1;
			const bool bBoundedAbove = ChildIndex > 0;
			const bool bBoundedBelow = RunEnd + 1 < InOutChildren.Num();

			if (bBoundedAbove && bBoundedBelow)
			{
				const double UpperBound = InOutChildren[ChildIndex - 1].SubPriority;
				const double LowerBound = InOutChildren[RunEnd + 1].SubPriority;
				const double Step = (UpperBound - LowerBound) / static_cast<double>(RunCount + 1);

				// Refuse unless the new spacing leaves room to insert another row
				if (Step < 2.0 * MinSubPriorityGap)
				{
					return false;
				}

				for (int32 Index = 0; Index < RunCount; ++Index)
				{
					InOutChildren[ChildIndex + Index].NewSubPriority = UpperBound - Step * static_cast<double>(Index + 1);
				}
			}
			else if (bBoundedAbove)
			{
				// Nothing below the run, so step down from the row above it.
				const double UpperBound = InOutChildren[ChildIndex - 1].SubPriority;
				for (int32 Index = 0; Index < RunCount; ++Index)
				{
					InOutChildren[ChildIndex + Index].NewSubPriority = UpperBound - static_cast<double>(Index + 1);
				}
			}
			else if (bBoundedBelow)
			{
				// Nothing above the run, so step up from the row below it.
				const double LowerBound = InOutChildren[RunEnd + 1].SubPriority;
				for (int32 Index = 0; Index < RunCount; ++Index)
				{
					InOutChildren[ChildIndex + Index].NewSubPriority = LowerBound + static_cast<double>(RunCount - Index);
				}
			}
			else
			{
				// The whole group is being renormalized, so it can start from zero.
				for (int32 Index = 0; Index < RunCount; ++Index)
				{
					InOutChildren[ChildIndex + Index].NewSubPriority = static_cast<double>(RunCount - 1 - Index);
				}
			}

			ChildIndex = RunEnd + 1;
		}

		return true;
	}

	/** Writes the computed sub-priorities to the rows they belong to. */
	void ApplyRenormalizedPriorities(Editor::DataStorage::ICoreProvider& InDataStorage, const FPlannedGroup& InGroup)
	{
		for (const FChildPriority& Child : InGroup.Children)
		{
			if (Child.EntryIndex != INDEX_NONE)
			{
				WritePriorityEntry(InDataStorage, InGroup.Entries[Child.EntryIndex], Child.NewSubPriority);
			}
		}
	}

	/**
	 * Renormalizes each group holding at least two entries, in one transaction. Does nothing if any group cannot be renormalized.
	 * @param OutError Set to the reason a group could not be renormalized
	 * @return The number of rows renormalized, or unset when a gap was too narrow.
	 */
	TOptional<int32> RenormalizeGroups(Editor::DataStorage::ICoreProvider& InDataStorage,
		const TMap<Editor::DataStorage::RowHandle, TArray<FPriorityEntry>>& InGroups, const FText& InTransactionLabel, FText& OutError)
	{
		using namespace Editor::DataStorage;

		TArray<FPlannedGroup> PlannedGroups;
		int32 RenormalizedCount = 0;

		for (const TPair<RowHandle, TArray<FPriorityEntry>>& Group : InGroups)
		{
			if (Group.Value.Num() < 2)
			{
				continue;
			}

			FPlannedGroup Planned;
			Planned.Entries = Group.Value;
			Planned.Children = CollectChildPriorities(InDataStorage, Group.Key, Group.Value);
			if (!ComputeRenormalizedPriorities(Planned.Children))
			{
				OutError = LOCTEXT("RenormNoRoom", "Not enough room between the rows that aren't selected. Renormalize the whole layer or whole cluster instead.");
				return {};
			}

			// Entries whose rows have left the group are not written, so count the marked children
			for (const FChildPriority& Child : Planned.Children)
			{
				RenormalizedCount += Child.EntryIndex != INDEX_NONE ? 1 : 0;
			}

			PlannedGroups.Add(MoveTemp(Planned));
		}

		if (RenormalizedCount > 0)
		{
			FScopedTransaction Transaction(InTransactionLabel);

			for (const FPlannedGroup& Planned : PlannedGroups)
			{
				ApplyRenormalizedPriorities(InDataStorage, Planned);
			}
		}

		return RenormalizedCount;
	}
}

void SMegaMeshSettingsWidget::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(FilterSettings);
}

void SMegaMeshSettingsWidget::Construct(const FArguments& InArgs)
{
	static const FName NAME_VisibleHoveredBrush = TEXT("Level.VisibleHighlightIcon16x");



	FSlimHorizontalToolBarBuilder Toolbar(nullptr, FMultiBoxCustomization::None);
	Toolbar.SetStyle(&FMegaMeshEditorUIStyle::Get().Get(), "OutlinerToolbar");

	PreviousBoundsFilterActor = nullptr;
	FilterSettings = NewObject<UFilterSettings>();	
	FilterSettings->GetOnModified().AddSP(this, &SMegaMeshSettingsWidget::OnFilterSettingsModified);
	DetailsView = SMegaMeshSettingsWidgetLocals::MakeDetailsView();
	FilterDetailsView = SMegaMeshSettingsWidgetLocals::MakeFilterDetailsView();

	if (FilterSettings)
	{
		FilterDetailsView->SetObject(FilterSettings);
	}

	Toolbar.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateLambda(
			[this]()
			{
				FMenuBuilder Menu(true, nullptr);

				Menu.AddMenuEntry(LOCTEXT("SMegaMeshSettingsWidget_FindInContentBrowser", "Find in Content Browser"),
					FText::GetEmpty(),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "ContentBrowser.TabIcon"),
					FUIAction(
						FExecuteAction::CreateRaw(this, &SMegaMeshSettingsWidget::OpenDefinitionInContentBrowser),
						FCanExecuteAction::CreateRaw(this, &SMegaMeshSettingsWidget::CanOpenDefinitionInContentBrowser)
					));

				Menu.AddMenuEntry(LOCTEXT("SMegaMeshSettingsWidget_OpenDefinitionAsset", "Open Definition Asset"),
					FText::GetEmpty(),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
					FUIAction(
						FExecuteAction::CreateRaw(this, &SMegaMeshSettingsWidget::OpenDefinitionAssetEditor),
						FCanExecuteAction::CreateRaw(this, &SMegaMeshSettingsWidget::CanOpenDefinitionInContentBrowser)
					));

				return Menu.MakeWidget();
			}),
		TAttribute<FText>(),
		TAttribute<FText>(),
		TAttribute<FSlateIcon>(),
		true
	);

	OnMegaMeshSelectorOpening();

	bool bUseHierarchyViewer = CVarMeshPartitionOutlinerEnableTedsHierarchyWidget->GetBool();

	TSharedPtr<SWidget> OutlinerWidget;
	using namespace Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetDataStorage())
	{
		if (!AreEditorDataStorageFeaturesEnabled())
		{
			OutlinerWidget = SNew(STextBlock)
				.Text(LOCTEXT("TEDSPluginNotEnabledText", "You need to enable the Typed Element Data Storage plugin to see the table viewer!"));
		}
		else
		{
			if (!bUseHierarchyViewer)
			{
				OutlinerWidget = Outliner = CreateOutlinerWidget().ToSharedPtr();
			}
			else
			{
				HierarchyViewer = CreateHierarchyWidget().ToSharedPtr();

				HierarchyViewer->SetDropHandler(
					MakeUnique<FMeshPartitionModifierReorderDropHandler>(
						HierarchyViewer, nullptr));

				OutlinerWidget = HierarchyViewer.ToSharedRef();

				if (ICoreProvider* ContextMenuDataStorage = GetDataStorage())
				{
					const RowHandle WidgetRow = HierarchyViewer->GetWidgetRowHandle();
					if (FWidgetContextMenuColumn* ContextMenuColumn = ContextMenuDataStorage->GetColumn<FWidgetContextMenuColumn>(WidgetRow))
					{
						ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
						ContextMenuColumn->OnContextMenuOpening->BindSP(this, &SMegaMeshSettingsWidget::BuildContextMenu);
					}
				}
			}
		}
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FMegaMeshEditorUIStyle::Get()->GetBrush(TEXT("BlackBorderFillBrush")))
		[
			SNew(SVerticalBox)

			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.Padding(5,2,5,7)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(EHorizontalAlignment::HAlign_Left)
					[
						SAssignNew(MegaMeshSelector, SComboBox<TSharedPtr<FMegaMeshEntry>>)
						.OptionsSource(&MegaMeshList)
						.InitiallySelectedItem(ActiveMegaMesh)
						.OnSelectionChanged(this, &SMegaMeshSettingsWidget::OnComboBoxSelectionChanged)
						.OnGenerateWidget(this, &SMegaMeshSettingsWidget::GenerateMegaMeshEntry)
						.OnComboBoxOpening(this, &SMegaMeshSettingsWidget::OnMegaMeshSelectorOpening)
						.ToolTipText(LOCTEXT("SMegaMeshSettingsWidget_SelectMegaMeshTooltip", "Select which Mesh Partition Actor and its modifiers to view."))
						[
							SNew(STextBlock)
							.Text(this, &SMegaMeshSettingsWidget::GetActiveMegaMeshLabel)
						]
						
						
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(EHorizontalAlignment::HAlign_Left)
					[						
						SNew(SButton)
						.OnClicked(this, &SMegaMeshSettingsWidget::OnMegaMeshSelectClicked)
						.ButtonStyle(&FMegaMeshEditorUIStyle::Get()->GetWidgetStyle<FButtonStyle>("OutlinerButton"))
						.IsEnabled(this, &SMegaMeshSettingsWidget::IsActiveMegaMesh)
						.ToolTipText(LOCTEXT("SMegaMeshSettingsWidget_SelectInEditorMegaMeshButtonTooltip","Select this Mesh Partition in Editor."))
						[
							SNew(SBox)
							.HAlign(EHorizontalAlignment::HAlign_Center)
							.VAlign(EVerticalAlignment::VAlign_Center)
							[
								SNew(SImage)							
								.Image(FAppStyle::GetBrush("Icons.SelectInViewport"))								
							]
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0)
					.HAlign(EHorizontalAlignment::HAlign_Center)
					[
						SNew(SBox)
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(EHorizontalAlignment::HAlign_Right)
					[
						SNew(SBorder)
						.BorderImage(FStyleDefaults::GetNoBrush())
						.VAlign(EVerticalAlignment::VAlign_Center)
						.Padding(0,0,10,0)
						[
							SAssignNew(DefinitionPath, STextBlock)
							.Text(this, &SMegaMeshSettingsWidget::GetActiveDefinitionLabel)
							.Justification(ETextJustify::InvariantLeft)
							.ToolTipText(LOCTEXT("SMegaMeshSettingsWidget_DefinitionTooltip", "Currently assigned Mesh Partition definition asset, if available."))
						]
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(EHorizontalAlignment::HAlign_Left)
					[
						Toolbar.MakeWidget()
					]
				]
			]

			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
					.Visibility_Lambda([bUseHierarchyViewer]() -> EVisibility
					{
						return bUseHierarchyViewer ? EVisibility::Visible : EVisibility::Collapsed;
					})
				[
					FilterDetailsView.ToSharedRef()
				]
			]
			+SVerticalBox::Slot()
			[
				SNew(SSplitter)
				.Orientation(EOrientation::Orient_Vertical)

				+SSplitter::Slot()
				[
					OutlinerWidget.IsValid() ? OutlinerWidget.ToSharedRef() : SNew(SBorder)
				]
				+ SSplitter::Slot()
				[
					SNew(SBox)
					.Padding(0,5)
					[
						DetailsView.ToSharedRef()
					]
				]
			]
		]

	];

	UpdateDetailsViewFromOutliner();
}

void SMegaMeshSettingsWidget::OnFilterSettingsModified(UObject*, FProperty*)
{
	using namespace Editor::DataStorage;
	using namespace Editor::Outliner;

	if (FilterSettings)
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName); Storage != nullptr)
		{
			if (PreviousBoundsFilterActor.IsValid())
			{
				RowHandle Row = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(PreviousBoundsFilterActor.Get()));
				if (Row != InvalidRowHandle)
				{
					Storage->RemoveColumn<FMegaMeshBoundsFilterSourceTag>(Row);
				}
			}

			if (FilterSettings->BoundsFilterActor.LoadSynchronous())
			{
				RowHandle Row = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(FilterSettings->BoundsFilterActor.Get()));
				if (Row != InvalidRowHandle)
				{
					Storage->AddColumn<FMegaMeshBoundsFilterSourceTag>(Row);
				}
				PreviousBoundsFilterActor = FilterSettings->BoundsFilterActor.LoadSynchronous();
			}
		}
	}
}

void SMegaMeshSettingsWidget::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	Super::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);


	if (!ActiveMegaMesh)
	{
		RebuildMegaMeshSelectionList();
		if (MegaMeshList.Num() > 0)
		{
			// The tag outlives the tab, so a reopened outliner resumes the previous pick
			using namespace Editor::DataStorage;

			ICoreProvider* const DataStorage = GetDataStorage();
			const TSharedPtr<FMegaMeshEntry>* const PreviousEntry = DataStorage ? MegaMeshList.FindByPredicate([DataStorage](const TSharedPtr<FMegaMeshEntry>& InEntry)
				{
					return DataStorage->HasColumns<FIsMegaMeshActiveInOutlinerTag>(InEntry->MegaMeshRow);
				}) : nullptr;

			ActiveMegaMesh = PreviousEntry ? *PreviousEntry : MegaMeshList[0];
			MegaMeshSelector->SetSelectedItem(ActiveMegaMesh);
		}
	}

	if (ActiveMegaMesh)
	{
		if (ActiveMegaMesh->MegaMesh.IsValid())
		{
			UMeshPartitionDefinition* const CurrentDefinition = ActiveMegaMesh->MegaMesh.Pin()->GetMeshPartitionDefinition();
			if (ActiveMegaMesh->Definition != CurrentDefinition)
			{
				ActiveMegaMesh->Definition = CurrentDefinition;

				// The details panel may be showing the swapped-out definition
				UpdateDetailsViewFromOutliner();
			}
		}
		else
		{
			ActiveMegaMesh = nullptr;
			UpdateDetailsViewFromOutliner();
		}
	}
	
}


TSharedRef<SSceneOutliner> SMegaMeshSettingsWidget::CreateOutliner(const FSceneOutlinerInitializationOptions& InInitOptions, const Editor::Outliner::FTedsOutlinerParams& InInitTedsOptions) const
{
	using namespace Editor::DataStorage;
	using namespace Editor::Outliner;

	ensureMsgf(AreEditorDataStorageFeaturesEnabled(), TEXT("Unable to initialize the Teds-Outliner before TEDS itself is initialized."));

	FSceneOutlinerInitializationOptions InitOptions(InInitOptions);
	FTedsOutlinerParams InitTedsOptions(InInitTedsOptions);

	InitOptions.ModeFactory = FCreateSceneOutlinerMode::CreateLambda([&InitTedsOptions](SSceneOutliner* Outliner)
		{
			InitTedsOptions.SceneOutliner = Outliner;

			return new FTedsOutlinerMode(InitTedsOptions);
		});
#if 0
	// Add the custom column that displays row handles
	if (InInitTedsOptions.bShowRowHandleColumn)
	{
		InitOptions.ColumnMap.Add(FSceneOutlinerRowHandleColumn::GetID(),
			FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 2,
				FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner)
					{
						return MakeShareable(new FSceneOutlinerRowHandleColumn(InSceneOutliner));
					})));
	}
#endif

	InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::Label(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 10));
	
	TSharedRef<SSceneOutliner> TedsOutlinerShared = SNew(SSceneOutliner, InitOptions);
	return TedsOutlinerShared;
}

// NOTE: this is the LEGACY Mesh Partition Outliner implementation, only used when the cvar
// MeshPartitionOutliner.EnableTedsHierarchyWidget is false (it defaults to true). The implementation
// normally shown in the editor is the STedsCompositeHierarchyViewer built by CreateHierarchyWidget()
// below. Changes to columns, selection behavior, etc. usually need to be made in BOTH functions.
TSharedRef<SSceneOutliner> SMegaMeshSettingsWidget::CreateOutlinerWidget()
{
	using namespace Editor;

	using namespace DataStorage::Queries;
	using namespace Editor::Outliner;
 
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	// The Outliner is populated with Actors and Entities
	DataStorage::FQueryDescription OutlinerQueryDescription =
		Select()
		.Where( ( (TColumn<FIsMegaMeshModifierTag>() && TColumn<FMegaMeshNotHiddenInOutlinerTag>()) || TColumn<FIsMeshPartitionGroupingRowTag>()) && TColumn<FIsMegaMeshActiveInOutlinerTag>() )
		.Compile();

	FMetaData GenericMetaData = FMetaData();
	GenericMetaData.AddOrSetMutableData("bAllowSorting", false);
	GenericMetaData.AddOrSetMutableData("bColumnInitialSortIsAscending", false);
	
	const TMap<TWeakObjectPtr<const UScriptStruct>, FTedsOutlinerColumnParams> ColumnParams =
	{
		{ FMegaMeshBuildUpToThisLayerColumn::StaticStruct(),
			FTedsOutlinerColumnParams(FTedsOutlinerColumnParams::EColumnPriorityGroup::Left) },
		{ FMeshPartitionModifierEnabledStateColumn::StaticStruct(),
			FTedsOutlinerColumnParams(FTedsOutlinerColumnParams::EColumnPriorityGroup::Left) },
		{ FTypedElementPackageReference::StaticStruct(),
			FTedsOutlinerColumnParams(FTedsOutlinerColumnParams::EColumnPriorityGroup::Right) }
	};
	const FTedsOutlinerColumnDescription ColumnDescription ({
		FMegaMeshBuildUpToThisLayerColumn::StaticStruct(),
		FMeshPartitionModifierEnabledStateColumn::StaticStruct(),
		FTypedElementLabelColumn::StaticStruct(),
		FParentActorRefColumn::StaticStruct(),
		FMegaMeshDrawBoundsColumn::StaticStruct(),
		FMegaMeshPriorityColumn::StaticStruct(),
		FMegaMeshModifierTiming::StaticStruct(),
		FTypedElementClassTypeInfoColumn::StaticStruct(),
		FTypedElementPackageReference::StaticStruct()
	}, ColumnParams, {}, GenericMetaData);

	FSceneOutlinerInitializationOptions InitOptions;
	InitOptions.bShowHeaderRow = true;
	InitOptions.FilterBarOptions.bHasFilterBar = true;
	InitOptions.bShowTransient = true;
	InitOptions.OutlinerIdentifier = "MegaMeshOutliner";
	InitOptions.PrimaryColumnName = FName(FTypedElementLabelColumn::StaticStruct()->GetDisplayNameText().ToString());


	FTedsOutlinerParams Params(nullptr);
	Params.QueryDescription = OutlinerQueryDescription;
	Params.bShowRowHandleColumn = false;
	Params.ColumnDescription = ColumnDescription;
	Params.CellWidgetPurpose = IUiProvider::FPurposeInfo(TEXT("MegaMesh"), TEXT("Outliner"), NAME_None).GeneratePurposeID();
	Params.LabelWidgetPurpose = IUiProvider::FPurposeInfo(TEXT("MegaMesh"), TEXT("Outliner"), TEXT("LayerName")).GeneratePurposeID();
	Params.HeaderWidgetPurpose = IUiProvider::FPurposeInfo(TEXT("MegaMesh"), TEXT("OutlinerHeader"), NAME_None).GeneratePurposeID();

	const FTedsOutlinerHierarchyData::FGetParentRowHandle RowHandleGetter = FTedsOutlinerHierarchyData::FGetParentRowHandle::CreateLambda([](const void* InColumnData)
		{
			if (const FTableRowParentColumn* ParentColumn = static_cast<const FTableRowParentColumn*>(InColumnData))
			{
				return ParentColumn->Parent;
			}
			return InvalidRowHandle;
		});

	const FTedsOutlinerHierarchyData::FGetChildrenRowsHandles ChildrenRowHandlesGetter = FTedsOutlinerHierarchyData::FGetChildrenRowsHandles::CreateLambda([](void* InColumnData)
		{
			struct MegaMeshOutlinerSorter
			{
				MegaMeshOutlinerSorter(TMap<RowHandle, int32> OrderingMap)
					: Ordering(OrderingMap)
				{}

				bool operator()(const RowHandle& A, const RowHandle& B) const
				{
					return Ordering[A] < Ordering[B];
				}

				TMap<RowHandle, int32> Ordering;
			};


			if (FMegaMeshRowParentColumn* ParentColumn = static_cast<FMegaMeshRowParentColumn*>(InColumnData))
			{
				ParentColumn->Children.Reset(ParentColumn->ChildrenSet.Num());
				for (TTuple<RowHandle, int32> Handle : ParentColumn->ChildrenSet)
				{
					ParentColumn->Children.Emplace(Handle.Key);
				}
				ParentColumn->Children.Sort<MegaMeshOutlinerSorter>(MegaMeshOutlinerSorter(ParentColumn->ChildrenSet));
				return TArrayView<RowHandle>(ParentColumn->Children);
			}

			return TArrayView<RowHandle>();
		});

	const FTedsOutlinerHierarchyData::FSetParentRowHandle RowHandleSetter = FTedsOutlinerHierarchyData::FSetParentRowHandle::CreateLambda([](void* InColumnData,
		RowHandle InRowHandle)
		{
			if (FMegaMeshRowParentColumn* ParentColumn = static_cast<FMegaMeshRowParentColumn*>(InColumnData))
			{
				ParentColumn->Parent = InRowHandle;
			}
		});

	Params.HierarchyData = MakeShared<FTedsOutlinerLegacyHierarchyInterface>(FTedsOutlinerHierarchyData(FMegaMeshRowParentColumn::StaticStruct(), RowHandleGetter, RowHandleSetter, ChildrenRowHandlesGetter));

	const FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	if (LevelEditorModule)
	{
		if (auto LevelEditor = LevelEditorModule->GetLevelEditorInstance().Pin())
		{
			Params.SelectionSet = LevelEditor->GetMutableElementSelectionSet();
		}
	}

	TSharedRef<SSceneOutliner> TEDSOutlinerShared = CreateOutliner(InitOptions, Params);

	DataStorage::RowHandle OutlinerRow = Storage->LookupMappedRow(MappingDomain, DataStorage::FMapKey(TEDSOutlinerShared->GetOutlinerIdentifier()));

	if (FTedsOutlinerSelectionChangeColumn* SelectionChangeColumn = Storage->GetColumn<FTedsOutlinerSelectionChangeColumn>(OutlinerRow))
	{
		if (!SelectionChangeColumn->OnSelectionChanged)
		{
			SelectionChangeColumn->OnSelectionChanged = MakeShared<UE::Editor::Outliner::FOnTedsOutlinerSelectionChanged>();
		}
		SelectionChangeColumn->OnSelectionChanged->AddLambda([this](ESelectInfo::Type SelectionType)
		{
			OnOutlinerSelectionChanged(SelectionType);
		});
	}

	return TEDSOutlinerShared;
}

// NOTE: this is the ACTIVE Mesh Partition Outliner implementation (the cvar
// MeshPartitionOutliner.EnableTedsHierarchyWidget defaults to true). The legacy SSceneOutliner-based
// implementation in CreateOutlinerWidget() above is still selectable via the cvar, so changes to
// columns, selection behavior, etc. usually need to be made in BOTH functions.
TSharedRef<UE::Editor::DataStorage::STedsCompositeHierarchyViewer> SMegaMeshSettingsWidget::CreateHierarchyWidget()
{

	using namespace Editor;

	using namespace DataStorage::Queries;
	using namespace Editor::Outliner;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	DataStorage::FQueryDescription OutlinerQueryDescription =
		Select()
		.Where(((TColumn<FIsMegaMeshModifierTag>() && TColumn<FMegaMeshNotHiddenInOutlinerTag>()) || TColumn<FIsMeshPartitionGroupingRowTag>()) && TColumn<FIsMegaMeshActiveInOutlinerTag>())
		.Compile();

	TSharedRef<QueryStack::FQueryNode> ReferenceQueryNode =
		MakeShared<QueryStack::FQueryNode>(*Storage, OutlinerQueryDescription);
	TSharedPtr<QueryStack::IRowNode> FinalNode = nullptr;

	if (ReferenceQueryNode->GetQuery() != InvalidQueryHandle)
	{
		FinalNode =
			MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
				ReferenceQueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
	}
	else
	{
		FinalNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
	}
	UMegaMeshTedsFactory* Factory = Storage->FindFactory<UMegaMeshTedsFactory>();
	TSharedPtr<FHierarchyViewerData> HierarchyData = MakeShared<FHierarchyViewerData>(*Storage, Factory->MegaMeshHierarchy);
	IUiProvider::FPurposeID CellWidgetPurpose = IUiProvider::FPurposeInfo(TEXT("MegaMesh"), TEXT("Outliner"), NAME_None).GeneratePurposeID();
	IUiProvider::FPurposeID HeaderWidgetPurpose = IUiProvider::FPurposeInfo(TEXT("MegaMesh"), TEXT("OutlinerHeader"), NAME_None).GeneratePurposeID();
	TSharedPtr<FMetaData> GenericMetaData = MakeShared<FMetaData>();
	GenericMetaData->AddOrSetMutableData("bAllowSorting", false);
	GenericMetaData->AddOrSetMutableData("bColumnInitialSortIsAscending", false);

	TSharedPtr<FColumnMetaData> TypeInfoColumnMetaData = MakeShared<FColumnMetaData>(FTypedElementClassTypeInfoColumn::StaticStruct(), FColumnMetaData::EFlags::None);
	TypeInfoColumnMetaData->AddOrSetMutableData("bColumnDisableSorting", true);

	TSharedPtr<FFilterCategory> MeshPartitionFilterCategory = MakeShared<FFilterCategory>(
		LOCTEXT("MeshPartitionFilterCategory","Mesh Partition"),
		LOCTEXT("MeshPartitionFilterCategory_Tooltip","Filters related to the Mesh Partition")
	);
	
	TArray<TSharedPtr<DataStorage::FTedsFilter>> Filters;

	{
		TConstQueryFunction<bool> FilterQuery =
			BuildConstQueryFunction<bool>([](TConstQueryContext<CurrentTableInfo> Context)
			{
				if (Context.CurrentTableHasColumns<FMegaMeshAffectsFilterBounds>())
				{
					return true;
				}
				return false;
			});

		Filters.Add(MakeShared<DataStorage::FTedsFilter>(
			FName(TEXT("ActorBoundsFilter")),
			LOCTEXT("ActorBoundsFilter", "Filter By Actor Bounds"),
			LOCTEXT("ActorBoundsFilter_Tooltip", "Use the selected Actor's bonuds to filter only those modifiers affecting that region."),
			FName(),
			MeshPartitionFilterCategory,
			MoveTemp(FilterQuery)
			));
	}


	TSharedPtr<STedsCompositeHierarchyViewer> ReferenceView = SNew(STedsCompositeHierarchyViewer, HierarchyData)
		.HierarchyViewerArgs(SHierarchyViewer::FArguments()	
			.AllNodeProvider(FinalNode)
			.Columns({
				FMegaMeshBuildUpToThisLayerColumn::StaticStruct(),
				FMeshPartitionModifierEnabledStateColumn::StaticStruct(),
				FTypedElementLabelColumn::StaticStruct(),
				FParentActorRefColumn::StaticStruct(),
				FMegaMeshDrawBoundsColumn::StaticStruct(),
				FMegaMeshPriorityColumn::StaticStruct(),
				FMegaMeshModifierTiming::StaticStruct(),
				FTypedElementClassTypeInfoColumn::StaticStruct(),
				FTypedElementPackageReference::StaticStruct()
				})
			.GenericMetaData(GenericMetaData)
			.ColumnMetaData({TypeInfoColumnMetaData})
			.CellWidgetPurpose(CellWidgetPurpose)
			.HeaderWidgetPurpose(HeaderWidgetPurpose)
			.PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
			.ListSelectionMode(ESelectionMode::Multi)
			.OnSelectionChanged_Lambda([this](RowHandle Row, ESelectInfo::Type SelectInfo)
				{
					OnOutlinerSelectionChanged(SelectInfo);
				})
			.EmptyRowsMessage(LOCTEXT("MegaMeshSettings_NoRows", "No modifiers found for this Mesh Partition instance."))
			.ShowDropIndicator(true))
			.Filters(Filters)
		;

	ReferenceView->ExpandAll();

	return ReferenceView.ToSharedRef();
}

void SMegaMeshSettingsWidget::OnComboBoxSelectionChanged(TSharedPtr<FMegaMeshEntry> InNewSelection, ESelectInfo::Type SelectInfo)
{
	using namespace Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetDataStorage())
	{
		// Not just ActiveMegaMesh: a previous instance of this tab may have left another row tagged.
		// Every caller rebuilds MegaMeshList first, so it covers all partition rows.
		for (const TSharedPtr<FMegaMeshEntry>& Entry : MegaMeshList)
		{
			const bool bIsNewSelection = InNewSelection && (Entry->MegaMeshRow == InNewSelection->MegaMeshRow);

			if (!bIsNewSelection && DataStorage->HasColumns<FIsMegaMeshActiveInOutlinerTag>(Entry->MegaMeshRow))
			{
				DataStorage->RemoveColumns<FIsMegaMeshActiveInOutlinerTag>(Entry->MegaMeshRow);
			}
		}

		if (InNewSelection)
		{
			ActiveMegaMesh = InNewSelection;
			DataStorage->AddColumns<FIsMegaMeshActiveInOutlinerTag>(ActiveMegaMesh->MegaMeshRow);

			if (ActiveMegaMesh->MegaMesh.IsValid())
			{
				ActiveMegaMesh->Definition = ActiveMegaMesh->MegaMesh.Pin()->GetMeshPartitionDefinition();
			}

			UpdateDetailsViewFromOutliner();
			return;
		}
	}

	DefinitionPath->SetText(LOCTEXT("MegaMeshSettingsWidget_NoMegaMesh", "No Mesh Partition Selected"));
	ActiveMegaMesh.Reset();
	UpdateDetailsViewFromOutliner();
}

TSharedRef<SWidget> SMegaMeshSettingsWidget::GenerateMegaMeshEntry(TSharedPtr<FMegaMeshEntry> InItem)
{
	if (InItem)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(InItem->MegaMeshLabel));
	}
	else
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("MegaMeshSettingsWidget_InvalidMegaMeshRef", "Invalid Mesh Partition Reference"));
	}
}

void SMegaMeshSettingsWidget::RebuildMegaMeshSelectionList()
{
	TArray<TSharedPtr<FMegaMeshEntry>> MegaMeshListTemp;

	using namespace Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetDataStorage())
	{
		if (UMegaMeshTedsFactory* Factory = DataStorage->FindFactory<UMegaMeshTedsFactory>(); Factory)
		{
			DataStorage->RunQuery(Factory->MegaMeshQuery, Queries::CreateDirectQueryCallbackBinding(
				[this, &MegaMeshListTemp](IDirectQueryContext& Context, const RowHandle Row, const FTypedElementUObjectColumn& ObjectRef)
				{
					TSharedPtr<FMegaMeshEntry> Entry = MakeShared<FMegaMeshEntry>();
					Entry->MegaMesh = Cast<AMeshPartition>(ObjectRef.Object);
					Entry->MegaMeshRow = Row;
					if (Entry->MegaMesh.IsValid())
					{
						Entry->MegaMeshLabel = Entry->MegaMesh.Pin()->GetActorLabel();
					}
					MegaMeshListTemp.Add(Entry);

				}));
		}
	}

	MegaMeshListTemp.Sort([](const TSharedPtr<FMegaMeshEntry>& A, const TSharedPtr<FMegaMeshEntry>& B)
		{
			if (A.IsValid() && B.IsValid())
			{
				return A->MegaMeshLabel.Compare(B->MegaMeshLabel) < 0;
			}
			else
			{
				return A.IsValid() ? true : false;
			}
		});

	if (!Algo::Compare(MegaMeshListTemp, MegaMeshList, [](const TSharedPtr<FMegaMeshEntry>& A, const TSharedPtr<FMegaMeshEntry>& B)
		{
			if (A.IsValid() && B.IsValid())
			{
				return A->MegaMeshRow == B->MegaMeshRow;
			}
			else
			{
				return false;
			}
		}))
	{
		RowHandle LastSelectedMegaMeshRow = InvalidRowHandle;
		if (ActiveMegaMesh)
		{
			LastSelectedMegaMeshRow = ActiveMegaMesh->MegaMeshRow;
		}

		MegaMeshList = MoveTemp(MegaMeshListTemp);

		if (MegaMeshSelector)
		{
			MegaMeshSelector->RefreshOptions();
			ActiveMegaMesh.Reset();
			if (LastSelectedMegaMeshRow != InvalidRowHandle)
			{
				TSharedPtr<FMegaMeshEntry>* Entry = MegaMeshList.FindByPredicate([LastSelectedMegaMeshRow](const TSharedPtr<FMegaMeshEntry>& Entry)
					{
						return Entry->MegaMeshRow == LastSelectedMegaMeshRow;
					});
				if (Entry)
				{
					ActiveMegaMesh = *Entry;
				}

			}
			MegaMeshSelector->SetSelectedItem(ActiveMegaMesh);
		}

	}
}

void SMegaMeshSettingsWidget::OnMegaMeshSelectorOpening()
{
	RebuildMegaMeshSelectionList();
}

FText SMegaMeshSettingsWidget::GetActiveMegaMeshLabel() const
{
	if (ActiveMegaMesh)
	{
		return FText::FromString(ActiveMegaMesh->MegaMeshLabel);
	}
	else
	{
		return LOCTEXT("MegaMeshSettingsWidget_NoMegaMeshSelected", "No Mesh Partition Selected");
	}

}
FText SMegaMeshSettingsWidget::GetActiveDefinitionLabel() const
{
	if (ActiveMegaMesh)
	{
		return SMegaMeshSettingsWidgetLocals::GenerateDefinitionPathString(ActiveMegaMesh->Definition.IsValid() ? ActiveMegaMesh->Definition.Get() : nullptr);
	}
	else
	{
		return LOCTEXT("MegaMeshSettingsWidget_NoMegaMesh", "No Mesh Partition Selected");
	}
}

void SMegaMeshSettingsWidget::OnOutlinerSelectionChanged(ESelectInfo::Type SelectInfo)
{
	UpdateDetailsViewFromOutliner();
	if (SelectInfo != ESelectInfo::Direct)
	{
		UpdateLevelSelectionFromOutliner();
	}
}

void SMegaMeshSettingsWidget::UpdateDetailsViewFromOutliner()
{
	TArray<UObject*> SelectedObjects;

	if (Outliner.IsValid())
	{
		TArray<FSceneOutlinerTreeItemPtr> SelectedItems = Outliner->GetSelectedItems();
		SelectedObjects.Reserve(SelectedItems.Num());
		for (FSceneOutlinerTreeItemPtr& SelectedItem : SelectedItems)
		{
			UObject* Object = SMegaMeshSettingsWidgetLocals::GetModifierOrClusterFromOutlinerItem(*SelectedItem);
			if (Object)
			{
				SelectedObjects.Add(Object);
			}
		}


		if (SelectedObjects.Num() > 0)
		{
			DetailsView->SetObjects(SelectedObjects);
			return;
		}
	}

	if (HierarchyViewer)
	{
		using namespace Editor::DataStorage;
		ICoreProvider* DataStorage = GetDataStorage();
		if (!DataStorage)
		{
			return;
		}

		HierarchyViewer->ForEachSelectedRow([DataStorage, &SelectedObjects](RowHandle SelectedRow)
			{
				if (UObject* const Object = SMegaMeshSettingsWidgetLocals::GetModifierOrClusterFromRow(*DataStorage, SelectedRow))
				{
					SelectedObjects.Add(Object);
				}
			});
			
			
		if (SelectedObjects.Num() > 0)
		{
			DetailsView->SetObjects(SelectedObjects);
			return;
		}

	}

	// With no modifier or cluster selected, e.g. a selected layer row, show the active definition asset so it can be edited in place
	UMeshPartitionDefinition* ActiveDefinition = nullptr;
	if (ActiveMegaMesh.IsValid())
	{
		ActiveDefinition = ActiveMegaMesh->Definition.Get();
	}
	DetailsView->SetObject(ActiveDefinition);
}

void SMegaMeshSettingsWidget::UpdateLevelSelectionFromOutliner()
{
	TGuardValue<bool> UpdateGuard(bUpdatingLevelSelectionFromOutliner, true);

	TArray<UObject*> SelectedObjects;

	if (Outliner.IsValid())
	{
		TArray<FSceneOutlinerTreeItemPtr> SelectedItems = Outliner->GetSelectedItems();
		SelectedObjects.Reserve(SelectedItems.Num());
		for (FSceneOutlinerTreeItemPtr& SelectedItem : SelectedItems)
		{
			UObject* Object = SMegaMeshSettingsWidgetLocals::GetModifierOrClusterFromOutlinerItem(*SelectedItem);
			if (Object)
			{
				SelectedObjects.Add(Object);
			}
		}

		if (SelectedObjects.Num() > 0)
		{
			for (UObject* Object : SelectedObjects)
			{
				SMegaMeshSettingsWidgetLocals::SelectModifierOrCluster(Object, true, true);
			}
		}
	}

	if (HierarchyViewer)
	{
		using namespace Editor::DataStorage;
		ICoreProvider* DataStorage = GetDataStorage();
		if (!DataStorage)
		{
			return;
		}

		HierarchyViewer->ForEachSelectedRow([DataStorage, &SelectedObjects](RowHandle SelectedRow)
			{
				if (UObject* const Object = SMegaMeshSettingsWidgetLocals::GetModifierOrClusterFromRow(*DataStorage, SelectedRow))
				{
					SelectedObjects.Add(Object);
				}
			});


		if (SelectedObjects.Num() > 0)
		{
			GEditor->SelectNone(true, true);
			GEditor->GetSelectedComponents()->Modify();
			GEditor->GetSelectedActors()->Modify();
			GEditor->GetSelectedComponents()->BeginBatchSelectOperation();
			GEditor->GetSelectedActors()->BeginBatchSelectOperation();
			for (UObject* Object : SelectedObjects)
			{
				SMegaMeshSettingsWidgetLocals::SelectModifierOrCluster(Object, true, false);
			}
			GEditor->GetSelectedActors()->EndBatchSelectOperation();
			GEditor->GetSelectedComponents()->EndBatchSelectOperation();
			GEditor->NoteSelectionChange();
		}

	}
}


void SMegaMeshSettingsWidget::UpdateActiveMeshPartitionFromLevelSelection(USelection& InSelection)
{
	TArray<AActor*> SelectedActors;
	InSelection.GetSelectedObjects<AActor>(SelectedActors);

	// Resolve sub-actors of a partition (modifier actors, preview sections, cluster groups) by walking up the attachment chain
	AMeshPartition* SelectedPartition = nullptr;
	for (AActor* SelectedActor : SelectedActors)
	{
		for (AActor* Ancestor = SelectedActor; Ancestor != nullptr; Ancestor = Ancestor->GetAttachParentActor())
		{
			if (AMeshPartition* const AncestorPartition = Cast<AMeshPartition>(Ancestor))
			{
				SelectedPartition = AncestorPartition;
				break;
			}
		}
		if (SelectedPartition != nullptr)
		{
			break;
		}
	}

	if (SelectedPartition == nullptr)
	{
		return;
	}

	if (ActiveMegaMesh.IsValid() && ActiveMegaMesh->MegaMesh.Get() == SelectedPartition)
	{
		return;
	}

	// MegaMeshList is only rebuilt when the combo box opens, so a newly added partition may not have an entry yet
	RebuildMegaMeshSelectionList();

	const TSharedPtr<FMegaMeshEntry>* FoundEntry = MegaMeshList.FindByPredicate([SelectedPartition](const TSharedPtr<FMegaMeshEntry>& Entry)
		{
			return Entry.IsValid() && Entry->MegaMesh.Get() == SelectedPartition;
		});
	if (FoundEntry && MegaMeshSelector.IsValid())
	{
		MegaMeshSelector->SetSelectedItem(*FoundEntry);
	}
}

void SMegaMeshSettingsWidget::OnLevelSelectionChanged(UObject* InObject)
{
	using namespace UE::Editor::DataStorage;

	if (USelection* const SelectionForActivePartition = Cast<USelection>(InObject))
	{
		UpdateActiveMeshPartitionFromLevelSelection(*SelectionForActivePartition);
	}

	// Both viewers are null, nothing to update
	if (!Outliner.IsValid() && !HierarchyViewer.IsValid())
	{
		return;
	}

	ICoreProvider* DataStorage = GetDataStorage();

	const SMegaMeshSettingsWidgetLocals::FLevelSelection LevelSelection = SMegaMeshSettingsWidgetLocals::GatherLevelSelection();

	// Selecting a modifier component also selects its owning actor. Skip the actor-to-all-modifiers
	// fanout for these actors so sibling modifiers don't get selected along with the chosen one.
	TSet<const AActor*> ActorsWithSelectedModifiers;
	for (const UModifierComponent* const Modifier : LevelSelection.Modifiers)
	{
		ActorsWithSelectedModifiers.Add(Modifier->GetOwner());
	}

	if (Outliner.IsValid())
	{
		if (DataStorage)
		{
			UMegaMeshTedsFactory* Factory = DataStorage->FindFactory<UMegaMeshTedsFactory>();
			if (!Factory)
			{
				return;
			}

			TArray<RowHandle> ModifierRows;
			DataStorage->RunQuery(Factory->MegaMeshModifierQueryRW, Queries::CreateDirectQueryCallbackBinding(
				[&ModifierRows](IDirectQueryContext& Context, RowHandle Row)
				{
					ModifierRows.Add(Row);
				}));
			for (RowHandle ModifierRow : ModifierRows)
			{
				DataStorage->RemoveColumns<FTypedElementSelectionColumn>(ModifierRow);
			}

			for (UModifierComponent* Modifier : LevelSelection.Modifiers)
			{
				RowHandle ModifierRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain,
					FMapKeyView(Modifier));

				if (Modifier->IsSelected() && ModifierRow != InvalidRowHandle)
				{
					DataStorage->AddColumn(ModifierRow, FTypedElementSelectionColumn{ .SelectionSet = FName() });
				}
			}

			for (AActor* Actor : LevelSelection.Actors)
			{
				if (ActorsWithSelectedModifiers.Contains(Actor))
				{
					continue;
				}

				TInlineComponentArray< UModifierComponent*, 10> OwnedModifiers;
				Actor->GetComponents<UModifierComponent>(OwnedModifiers, false);

				for (UModifierComponent* Modifier : OwnedModifiers)
				{
					RowHandle ModifierRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain,
						FMapKeyView(Modifier));
					if (ModifierRow != InvalidRowHandle)
					{
						DataStorage->AddColumn(ModifierRow, FTypedElementSelectionColumn{ .SelectionSet = FName() });
					}
				}
			}
		}
	}

	if (HierarchyViewer && DataStorage 
		&& !bUpdatingLevelSelectionFromOutliner // skip while outliner is pushing its own selection, as hierarchy should already be up to date
		&& !SMegaMeshSettingsWidgetLocals::LevelSelectionMatchesSelectedRows(*DataStorage, *HierarchyViewer, LevelSelection))
	{
		HierarchyViewer->ClearSelection();

		for (UModifierComponent* Modifier : LevelSelection.Modifiers)
		{
			RowHandle ModifierRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain,
				FMapKeyView(Modifier));

			if (ModifierRow != InvalidRowHandle)
			{
				HierarchyViewer->SetSelection(ModifierRow, true, ESelectInfo::Direct);					
			}
		}

		for (AActor* Actor : LevelSelection.Actors)
		{
			if (ActorsWithSelectedModifiers.Contains(Actor))
			{
				continue;
			}

			TInlineComponentArray< UModifierComponent*, 10> OwnedModifiers;
			Actor->GetComponents<UModifierComponent>(OwnedModifiers, false);

			for (UModifierComponent* Modifier : OwnedModifiers)
			{
				RowHandle ModifierRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain,
					FMapKeyView(Modifier));
				if (ModifierRow != InvalidRowHandle)
				{
					HierarchyViewer->SetSelection(ModifierRow, true, ESelectInfo::Direct);
				}
			}
		}

		// A cluster's members live on other actors, so a selected cluster is matched to its rows through them
		for (AActor* Actor : LevelSelection.Actors)
		{
			const AMeshPartitionCluster* const Cluster = Cast<AMeshPartitionCluster>(Actor);
			if (Cluster == nullptr)
			{
				continue;
			}

			for (const RowHandle ClusterRow : OutlinerHierarchy::FindClusterRows(*DataStorage, *Cluster))
			{
				HierarchyViewer->SetSelection(ClusterRow, true, ESelectInfo::Direct);
			}
		}

	}

}


void SMegaMeshSettingsWidget::OpenDefinitionInContentBrowser()
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	if (ActiveMegaMesh.IsValid() && ActiveMegaMesh->Definition.IsValid())
	{
		TArray<UObject*> ObjectsToBrowseTo;
		ObjectsToBrowseTo.Add(ActiveMegaMesh->Definition.Get());
		ContentBrowserModule.Get().SyncBrowserToAssets(ObjectsToBrowseTo);
	}
}

bool SMegaMeshSettingsWidget::CanOpenDefinitionInContentBrowser() const
{
	return ActiveMegaMesh.IsValid() && ActiveMegaMesh->Definition.IsValid();
}

void SMegaMeshSettingsWidget::OpenDefinitionAssetEditor()
{
	if (ActiveMegaMesh.IsValid() && ActiveMegaMesh->Definition.IsValid())
	{
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(ActiveMegaMesh->Definition.Get());
	}
}

FReply SMegaMeshSettingsWidget::OnMegaMeshSelectClicked()
{
	if (ActiveMegaMesh.IsValid())
	{
		GEditor->SelectNone(true, true);
		GEditor->SelectActor(ActiveMegaMesh->MegaMesh.Get(), true, true, true, true);
	}

	return FReply::Handled();
}

bool SMegaMeshSettingsWidget::IsActiveMegaMesh() const
{
	return ActiveMegaMesh.IsValid();
}

Editor::DataStorage::ICoreProvider* SMegaMeshSettingsWidget::GetDataStorage()
{
	using namespace Editor::DataStorage;
	return GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
}

Editor::DataStorage::IUiProvider* SMegaMeshSettingsWidget::GetDataStorageUI()
{
	using namespace Editor::DataStorage;
	return GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
}

Editor::DataStorage::ICompatibilityProvider* SMegaMeshSettingsWidget::GetDataStorageCompatibility()
{
	using namespace Editor::DataStorage;
	return GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
}

void SMegaMeshSettingsWidget::RenormalizeSelectedModifierPriorities()
{
	using namespace Editor::DataStorage;
	using namespace SMegaMeshSettingsWidgetLocals;

	ICoreProvider* DataStorage = GetDataStorage();
	if (!DataStorage || !HierarchyViewer)
	{
		return;
	}

	// Group by the row each entry sits under. Layer-level and each cluster's member-level priorities are considered separately.
	TMap<RowHandle, TArray<FPriorityEntry>> Groups;
	bool bClusterNotLoaded = false;

	HierarchyViewer->ForEachSelectedRow([DataStorage, &Groups, &bClusterNotLoaded](RowHandle SelectedRow)
	{
		FPriorityEntry Entry;
		const EPriorityEntryResult Result = MakePriorityEntry(*DataStorage, SelectedRow, Entry);
		if (Result == EPriorityEntryResult::ClusterNotLoaded)
		{
			bClusterNotLoaded = true;
			return;
		}
		if (Result == EPriorityEntryResult::NotAnEntry)
		{
			return;
		}

		if (const FMegaMeshRowParentColumn* ParentColumn = DataStorage->GetColumn<FMegaMeshRowParentColumn>(SelectedRow))
		{
			Groups.FindOrAdd(ParentColumn->Parent).Add(Entry);
		}
	});

	if (bClusterNotLoaded)
	{
		ShowNotification(LOCTEXT("RenormClusterNotLoaded", "Load the selected clusters to renormalize them."), 4.0f);
		return;
	}

	FText Error;
	const TOptional<int32> RenormalizedCount = RenormalizeGroups(*DataStorage, Groups,
		LOCTEXT("RenormTransaction", "Renormalize Modifier Priorities"), Error);
	if (!RenormalizedCount.IsSet())
	{
		ShowNotification(Error, 4.0f);
		return;
	}

	if (RenormalizedCount.GetValue() > 0)
	{
		ShowNotification(FText::Format(LOCTEXT("RenormDone", "Renormalized priorities for {0} entries."), RenormalizedCount.GetValue()), 3.0f);
	}
	else
	{
		ShowNotification(LOCTEXT("RenormSkipped", "Select at least two modifiers or clusters that share a layer or cluster."), 4.0f);
	}
}

bool SMegaMeshSettingsWidget::CanRenormalizeSelectedModifierPriorities() const
{
	return ActiveMegaMesh.IsValid();
}

void SMegaMeshSettingsWidget::RenormalizeLayerPriorities()
{
	using namespace Editor::DataStorage;
	using namespace SMegaMeshSettingsWidgetLocals;

	ICoreProvider* DataStorage = GetDataStorage();
	if (!DataStorage || !HierarchyViewer)
	{
		return;
	}

	// Only the direct children of the selected layer rows, standalone modifiers and cluster rows, are renormalized.
	// Cluster members are grandchildren and are left alone, since a member's own priority only orders it inside its cluster.
	TMap<RowHandle, TArray<FPriorityEntry>> Groups;
	bool bClusterNotLoaded = false;

	HierarchyViewer->ForEachSelectedRow([DataStorage, &Groups, &bClusterNotLoaded](RowHandle SelectedRow)
	{
		if (!DataStorage->HasColumns<FIsMegaMeshDefinitionLayerTag>(SelectedRow))
		{
			return;
		}

		TArray<FPriorityEntry>& Group = Groups.FindOrAdd(SelectedRow);
		for (const FSortableRow& Child : CollectOrderedChildren(*DataStorage, SelectedRow))
		{
			FPriorityEntry Entry;
			const EPriorityEntryResult Result = MakePriorityEntry(*DataStorage, Child.Row, Entry);
			if (Result == EPriorityEntryResult::ClusterNotLoaded)
			{
				// Skipping the cluster would leave behind exactly the unnormalized entry this command exists to fix.
				bClusterNotLoaded = true;
				return;
			}
			if (Result == EPriorityEntryResult::Ok)
			{
				Group.Add(Entry);
			}
		}
	});

	if (bClusterNotLoaded)
	{
		ShowNotification(LOCTEXT("RenormLayerClusterNotLoaded", "Load the layer's clusters to renormalize it."), 4.0f);
		return;
	}

	FText Error;
	const TOptional<int32> RenormalizedCount = RenormalizeGroups(*DataStorage, Groups,
		LOCTEXT("RenormLayerTransaction", "Renormalize Layer Priorities"), Error);
	if (!RenormalizedCount.IsSet())
	{
		ShowNotification(Error, 4.0f);
		return;
	}

	if (RenormalizedCount.GetValue() > 0)
	{
		ShowNotification(FText::Format(LOCTEXT("RenormLayerDone", "Renormalized priorities for {0} entries."), RenormalizedCount.GetValue()), 3.0f);
	}
	else
	{
		ShowNotification(LOCTEXT("RenormLayerNeedMultiple", "Layer needs at least two entries to renormalize."), 4.0f);
	}
}

namespace RevisionControlMenuLocals
{
	static TArray<FString> GetSelectedRowPackageNames(
		const Editor::DataStorage::ICoreProvider* DataStorage,
		const TSharedPtr<Editor::DataStorage::STedsCompositeHierarchyViewer>& HierarchyViewer)
	{
		TSet<FString> PackageNames;
		if (DataStorage != nullptr && HierarchyViewer.IsValid())
		{
			HierarchyViewer->ForEachSelectedRow([DataStorage, &PackageNames](Editor::DataStorage::RowHandle SelectedRow)
			{
				const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(SelectedRow);
				if (ObjectColumn)
				{
					const UObject* Object = ObjectColumn->Object.Get();
					if (IsValid(Object))
					{
						UPackage* Package = Object->GetPackage();
						if (Package != nullptr && Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient))
						{
							PackageNames.Add(Package->GetName());
						}
					}
				}
			});
		}
		return PackageNames.Array();
	}

	// Mirrors FSceneOutlinerSCCHandler::FillSourceControlSubMenu (the level editor outliner's Revision
	// Control submenu), operating on package names instead of outliner tree items
	static void FillRevisionControlSubMenu(FMenuBuilder& SubMenu, const TArray<FString>& PackageNames)
	{
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		const TArray<FString> Filenames = SourceControlHelpers::PackageFilenames(PackageNames);

		bool bCanCheckOut = false;
		bool bCanCheckIn = false;
		bool bCanShowHistory = false;
		for (const FString& Filename : Filenames)
		{
			const FSourceControlStatePtr State = Provider.GetState(Filename, EStateCacheUsage::Use);
			if (State.IsValid())
			{
				bCanCheckOut |= State->CanCheckout();
				bCanCheckIn |= State->CanCheckIn();
				bCanShowHistory |= State->IsSourceControlled() && !State->IsAdded();
			}
		}

		SubMenu.BeginSection("MeshPartitionRevisionControlActions", LOCTEXT("RevisionControlActionsHeading", "Revision Control"));

		if (bCanCheckOut)
		{
			SubMenu.AddMenuEntry(
				LOCTEXT("SCCCheckOut", "Check Out"),
				LOCTEXT("SCCCheckOutTooltip", "Checks out the selected rows' actor files from revision control."),
				FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.Actions.CheckOut"),
				FUIAction(FExecuteAction::CreateLambda([PackageNames]()
				{
					FEditorFileUtils::CheckoutPackages(PackageNames, nullptr, /*bErrorIfAlreadyCheckedOut=*/false);
				})));
		}

		if (bCanCheckIn)
		{
			SubMenu.AddMenuEntry(
				LOCTEXT("SCCCheckIn", "Check In"),
				LOCTEXT("SCCCheckInTooltip", "Checks in the selected rows' actor files to revision control."),
				FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.Actions.Submit"),
				FUIAction(FExecuteAction::CreateLambda([PackageNames]()
				{
					TArray<UPackage*> Packages;
					for (const FString& PackageName : PackageNames)
					{
						if (UPackage* Package = FindPackage(nullptr, *PackageName))
						{
							Packages.Add(Package);
						}
					}
					// Prompt the user to save any dirty packages they are trying to check in first
					const FEditorFileUtils::EPromptReturnCode UserResponse = FEditorFileUtils::PromptForCheckoutAndSave(Packages, true, true);
					if (UserResponse == FEditorFileUtils::EPromptReturnCode::PR_Success || UserResponse == FEditorFileUtils::EPromptReturnCode::PR_Declined)
					{
						FSourceControlWindows::PromptForCheckin(SourceControlHelpers::PackageFilenames(PackageNames), /*bUseSourceControlStateCache*/ true);
					}
				})));
		}

		SubMenu.AddMenuEntry(
			LOCTEXT("SCCRefresh", "Refresh"),
			LOCTEXT("SCCRefreshTooltip", "Updates the revision control status of the selected rows' actor files."),
			FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.Actions.Refresh"),
			FUIAction(FExecuteAction::CreateLambda([Filenames]()
			{
				const TSharedRef<FUpdateStatus> Operation = ISourceControlOperation::Create<FUpdateStatus>();
				Operation->SetForceUpdate(true);
				ISourceControlModule::Get().GetProvider().Execute(Operation, Filenames, EConcurrency::Asynchronous);
			})));

		if (bCanShowHistory)
		{
			SubMenu.AddMenuEntry(
				LOCTEXT("SCCHistory", "History"),
				LOCTEXT("SCCHistoryTooltip", "Displays the revision control revision history of the selected rows' actor files."),
				FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.Actions.History"),
				FUIAction(FExecuteAction::CreateLambda([PackageNames]()
				{
					FSourceControlWindows::DisplayRevisionHistory(PackageNames);
				})));
		}

		if (Provider.UsesChangelists())
		{
			SubMenu.AddSeparator();
			SubMenu.AddMenuEntry(
				LOCTEXT("SCCShowInChangelist", "Show in Changelist"),
				LOCTEXT("SCCShowInChangelistTooltip", "Show the selected rows' actor files in the Changelist window."),
				FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.ChangelistsTab"),
				FUIAction(FExecuteAction::CreateLambda([Filenames]()
				{
					ISourceControlWindowsModule::Get().SelectFiles(Filenames);
				})));
		}

		SubMenu.EndSection();
	}
}

TSharedPtr<SWidget> SMegaMeshSettingsWidget::BuildContextMenu()
{
	using namespace Editor::DataStorage;

	FMenuBuilder MenuBuilder(true, nullptr);

	// Check if any selected row is a layer.
	bool bHasSelectedLayer = false;
	if (const ICoreProvider* DataStorage = GetDataStorage(); DataStorage && HierarchyViewer)
	{
		HierarchyViewer->ForEachSelectedRow([DataStorage, &bHasSelectedLayer](RowHandle SelectedRow)
		{
			if (DataStorage->HasColumns<FIsMegaMeshDefinitionLayerTag>(SelectedRow))
			{
				bHasSelectedLayer = true;
			}
		});
	}

	if (bHasSelectedLayer)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RenormalizeLayerPriorities", "Renormalize Priorities for This Layer"),
			LOCTEXT("RenormalizeLayerPrioritiesTooltip", "Reassign evenly spaced priority values to the modifiers and clusters in the selected layer."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SMegaMeshSettingsWidget::RenormalizeLayerPriorities),
				FCanExecuteAction::CreateSP(this, &SMegaMeshSettingsWidget::CanRenormalizeSelectedModifierPriorities)
			)
		);
	}
	else
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RenormalizePriorities", "Renormalize Priorities"),
			LOCTEXT("RenormalizePrioritiesTooltip", "Respace the selected modifiers and clusters evenly between their unselected neighbors, so that drag-drop reordering works correctly."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SMegaMeshSettingsWidget::RenormalizeSelectedModifierPriorities),
				FCanExecuteAction::CreateSP(this, &SMegaMeshSettingsWidget::CanRenormalizeSelectedModifierPriorities)
			)
		);
	}

	// Revision control actions on the selected rows' actor files, matching the level editor outliner
	const TArray<FString> SelectedPackageNames = RevisionControlMenuLocals::GetSelectedRowPackageNames(GetDataStorage(), HierarchyViewer);
	if (ISourceControlModule::Get().IsEnabled() && SelectedPackageNames.Num() > 0)
	{
		MenuBuilder.AddSubMenu(
			LOCTEXT("RevisionControlSubMenu", "Revision Control"),
			LOCTEXT("RevisionControlSubMenuTooltip", "Revision control actions for the selected rows' actor files."),
			FNewMenuDelegate::CreateLambda([SelectedPackageNames](FMenuBuilder& SubMenu)
			{
				RevisionControlMenuLocals::FillRevisionControlSubMenu(SubMenu, SelectedPackageNames);
			}),
			/*bInOpenSubMenuOnClick*/ false,
			FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.Icon"));
	}

	return MenuBuilder.MakeWidget();
}

} // namespace UE::MeshPartition
#undef LOCTEXT_NAMESPACE
