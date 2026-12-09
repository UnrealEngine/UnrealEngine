// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionTedsFactory.h"

#include "MeshPartition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionPreviewSection.h"

#include "DataStorage/Features.h"

#include "Editor.h"

#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementIndexHasher.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "TedsActorTableNames.h"

#include "ActorDesc/TedsActorDescColumns.h"
#include "Columns/LayerOutlinerColumns.h"
#include "Columns/TedsOutlinerColumns.h"
#include "Widgets/SceneOutlinerWidget.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionInteractiveSection.h"
#include "MeshPartitionOutlinerFilterUtils.h"
#include "MeshPartitionOutlinerHierarchy.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

#include "UI/MeshPartitionLayerVisibilityWidget.h"
#include "UI/MeshPartitionModifierEnabledStateWidget.h"
#include "UI/MeshPartitionLayerBuildWidget.h"
#include "UI/MeshPartitionHierarchyWidget.h"
#include "UI/MeshPartitionLayerNameWidget.h"
#include "UI/MeshPartitionLayerPriorityWidget.h"
#include "UI/MeshPartitionBuildCostWidget.h"
#include "UI/MeshPartitionSccStatusWidget.h"
#include "UI/ParentActorWidget.h"
#include "Elements/Columns/TypedElementPackageColumns.h"

#include "ToolMenuSection.h"
#include "ToolMenu.h"

#define LOCTEXT_NAMESPACE "UMegaMeshTedsFactory"

namespace UE::MeshPartition
{
namespace UMegaMeshEditorUISubsystem::Local
{
	static const FName SceneMegaMeshesTableName("MegaMesh_SceneMegaMeshes");
	static const FName SceneMegaMeshDefinitionTableName("MegaMesh_SceneMegaMeshDefinitions");
	static const FName LayerVisibilityTableName("MegaMesh_LayerVisibilityTable");
	static const FName SceneMegaMeshesModifiersTableName("MegaMesh_SceneMegaMeshesModifiers");
	static const FName MegaMeshMappingDomain("MegaMesh");
	static const FName MegaMeshHierarchy("MegaMeshHierarchy");

	FString GenerateLayerMapKey(FName LayerID, const AMeshPartition& MegaMeshOwner)
	{
		return FString(LayerID.ToString() + FString::FromInt(MegaMeshOwner.GetUniqueID()));
	}

	FString GenerateLayerMapKey(int32 LayerIndex, const AMeshPartition& MegaMeshOwner)
	{
		return "Layer_" + FString::FromInt(LayerIndex) + "_M" + FString::FromInt(MegaMeshOwner.GetUniqueID());
	}

	FString GenerateClusterMapKey(const FString& LayerKey, const FSoftObjectPath& ClusterPath)
	{
		return LayerKey + "_C" + ClusterPath.ToString();
	}

#if WITH_EDITOR

	class FInverseTedsOutlinerFilter final : public UE::Editor::Outliner::FTedsOutlinerFilter
	{
	public:
		using FTedsOutlinerFilter::FTedsOutlinerFilter;
		virtual bool IsInverseFilter() const override { return true; }
	};

#endif

}

uint8 UMegaMeshTedsFactory::GetOrder() const
{
	// Run after the TEDS actor compatibility factories (default order 127) so the actor component
	// table exists when RegisterTables resolves it as the modifier table's source.
	return 200;
}

void UMegaMeshTedsFactory::PreRegister(Editor::DataStorage::ICoreProvider& DataStorage)
{

	if (UMeshPartitionEditorSubsystem* EditorSubsystem = UMeshPartitionEditorSubsystem::Get())
	{
		EditorSubsystem->OnMegaMeshChanged().AddUObject(this, &UMegaMeshTedsFactory::OnMegaMeshChanged);
		EditorSubsystem->OnMeshPartitionDefinitionModified().AddUObject(this, &UMegaMeshTedsFactory::OnMeshPartitionDefinitionModified);
	}

	using namespace Editor::DataStorage;
	MegaMeshTable = InvalidTableHandle;
	MegaMeshDefinitionTable = InvalidTableHandle;
	MegaMeshDefinitionLayerTable = InvalidTableHandle;
	MegaMeshModifierTable = InvalidTableHandle;

	DefinitionLayerQueryRO = InvalidQueryHandle;
	DefinitionLayerQueryRW = InvalidQueryHandle;
	DefinitionQuery = InvalidQueryHandle;
	MegaMeshQuery = InvalidQueryHandle;
	ActiveMeshPartitionQuery = InvalidQueryHandle;
	MegaMeshQueryRW = InvalidQueryHandle;
	UnresolvedRetrievalQuery = InvalidQueryHandle;
	ActiveLayerQuery = InvalidQueryHandle;
	BoundsFilterObjectQuery = InvalidQueryHandle;

#if WITH_EDITOR
	FEditorDelegates::MapChange.AddUObject(this, &UMegaMeshTedsFactory::CleanMegaMeshRows);
	FCoreDelegates::OnActorLabelChanged.AddUObject(this, &UMegaMeshTedsFactory::OnActorLabelChanged);
#endif
}

void UMegaMeshTedsFactory::PostRegister(Editor::DataStorage::ICoreProvider& DataStorage)
{
#if WITH_EDITOR
	if (UTedsOutlinerWidgetFactory* Factory = DataStorage.FindFactory<UTedsOutlinerWidgetFactory>())
	{
		Factory->RegisterExternalFilterProvider(
    	FName("MeshPartition"),
    	[](TArray<TSharedPtr<UE::Editor::Outliner::FTedsOutlinerFilter>>& Filters, Editor::DataStorage::ICoreProvider* DataStorage)
    	{
    		using namespace Editor::DataStorage;
    		using namespace Editor::DataStorage::Queries;
    		using namespace UE::Editor::Outliner;

    		TSharedRef<FFilterCategory> MeshPartitionCategory = MakeShared<FFilterCategory>(      
				LOCTEXT("MeshPartitionFilterCategory", "Mesh Partition"),
				LOCTEXT("MeshPartitionFilterCategoryTooltip", "Mesh Partition Filters")
			);

			//
			// Note: these filters run over all actors whenever a row is added/removed from the outliner. If they start showing up in performance testing we should
			// investigate replacing them with tag columns which can be folded into the query
			//

    		Filters.Add(MakeShared<FTedsOutlinerFilter>(
    			FName("MeshPartitionFilter"),
    			LOCTEXT("MeshPartitionFilterName", "Mesh Partition"),
    			LOCTEXT("MeshPartitionFilterTooltip", "Only show actors which are relevant to the Mesh Partition system."),
    			FName(),
    			MeshPartitionCategory,
    			BuildConstQueryFunction<bool>([DataStorage](TConstQueryContext<CurrentRowInfo, CurrentTableInfo> Context)
    			{
    				if (Context.CurrentTableHasColumns<FIsMegaMeshObjectTag>()
    					|| Context.CurrentTableHasColumns<FIsMegaMeshModifierTag>()
    					|| Context.CurrentTableHasColumns<FIsMeshPartitionGroupingRowTag>())
    				{
    					return true;
    				}

    				if (DataStorage)
    				{
    					if (const FTypedElementUObjectColumn* const ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Context.GetCurrentRow()))
    					{
    						if (const AActor* const Actor = Cast<AActor>(ObjectColumn->Object.Get()))
    						{
    							return OutlinerFilterUtils::IsRelevantToMeshPartition(*Actor);
    						}
    					}

    					if (const FWorldPartitionHandleColumn* const HandleColumn = DataStorage->GetColumn<FWorldPartitionHandleColumn>(Context.GetCurrentRow()))
    					{
    						if (HandleColumn->Handle.IsValid())
    						{
    							if (const FWorldPartitionActorDescInstance* const ActorDescInstance = *HandleColumn->Handle)
    							{
    								return OutlinerFilterUtils::IsRelevantToMeshPartition(*ActorDescInstance);
    							}
    						}
    					}
    				}

    				return true;
    			})
    		));

    		Filters.Add(MakeShared<UMegaMeshEditorUISubsystem::Local::FInverseTedsOutlinerFilter>(
    			FName("MeshPartitionShowBasesFilter"),
    			LOCTEXT("MeshPartitionShowBasesFilterName", "Show Mesh Partition Bases"),
    			LOCTEXT("MeshPartitionShowBasesFilterTooltip", "Show all actors with base mesh partition modifiers"),
    			FName(),
    			MeshPartitionCategory,
    			BuildConstQueryFunction<bool>([DataStorage](TConstQueryContext<CurrentRowInfo, CurrentTableInfo> Context)
    			{
    				if (DataStorage)
    				{
    					if (const FTypedElementUObjectColumn* const ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Context.GetCurrentRow()))
    					{
    						if (const AActor* const Actor = Cast<AActor>(ObjectColumn->Object.Get()))
    						{
    							// show the actor unless all of its modifiers are bases
    							return !OutlinerFilterUtils::HasOnlyBaseModifiers(*Actor);
    						}
    					}

    					if (const FWorldPartitionHandleColumn* const HandleColumn = DataStorage->GetColumn<FWorldPartitionHandleColumn>(Context.GetCurrentRow()))
    					{
    						if (HandleColumn->Handle.IsValid())
    						{
    							if (const FWorldPartitionActorDescInstance* const ActorDescInstance = *HandleColumn->Handle)
    							{
    								return !OutlinerFilterUtils::HasOnlyBaseModifiers(*ActorDescInstance);
    							}
    						}
    					}
    				}
    				return true;
    			})
    		));

    		Filters.Add(MakeShared<UMegaMeshEditorUISubsystem::Local::FInverseTedsOutlinerFilter>(
    			FName("MeshPartitionShowBuiltSectionsFilter"),
    			LOCTEXT("MeshPartitionShowBuiltSectionsFilterName", "Show Built Mesh Partition Sections"),
    			LOCTEXT("MeshPartitionShowBuiltSectionsFilterTooltip", "Show all built Mesh Partition sections"),
    			FName(),
    			MeshPartitionCategory,
    			BuildConstQueryFunction<bool>([DataStorage](TConstQueryContext<CurrentRowInfo, CurrentTableInfo> Context)
    			{
    				if (DataStorage)
    				{
    					if (const FTypedElementUObjectColumn* const ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Context.GetCurrentRow()))
    					{
    						if (const AActor* const Actor = Cast<AActor>(ObjectColumn->Object.Get()))
    						{
    							return !OutlinerFilterUtils::IsBuiltSection(*Actor);
    						}
    					}

    					if (const FWorldPartitionHandleColumn* const HandleColumn = DataStorage->GetColumn<FWorldPartitionHandleColumn>(Context.GetCurrentRow()))
    					{
    						if (HandleColumn->Handle.IsValid())
    						{
    							if (const FWorldPartitionActorDescInstance* const ActorDescInstance = *HandleColumn->Handle)
    							{
    								return !OutlinerFilterUtils::IsBuiltSection(*ActorDescInstance);
    							}
    						}
    					}
    				}
    				return true;
    			})
    		));
    	}
	);
	}
#endif
}

void UMegaMeshTedsFactory::RegisterTables(Editor::DataStorage::ICoreProvider& DataStorage,
	Editor::DataStorage::ICompatibilityProvider& CompatibilityDataStorage)
{
	using namespace Editor::DataStorage;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	MegaMeshTable = DataStorage.RegisterTable<
		FTypedElementUObjectColumn, FIsMegaMeshObjectTag, FMegaMeshRowParentColumn,
		FMegaMeshDrawBoundsColumn, FMegaMeshBuildToStatus, FMegaMeshTimingStatistics>(
			UMegaMeshEditorUISubsystem::Local::SceneMegaMeshesTableName,
			FTableRegistrationOptions{ .SourceTable = DataStorage.FindTable(StandardActorTableName) });

	MegaMeshDefinitionTable = DataStorage.RegisterTable<FTypedElementUObjectColumn, FIsMegaMeshDefinitionObjectTag>(
		UMegaMeshEditorUISubsystem::Local::SceneMegaMeshDefinitionTableName,
		FTableRegistrationOptions{ .SourceTable = DataStorage.FindTable(FName(TEXT("Editor_StandardUObjectTable"))) });

	TableHandle ModifierSourceTable = DataStorage.FindTable(ActorComponentTableName);
	if (!DataStorage.IsTableValid(ModifierSourceTable))
	{
		ModifierSourceTable = DataStorage.FindTable(FName(TEXT("Editor_StandardUObjectTable")));
	}

	MegaMeshModifierTable = DataStorage.RegisterTable<
		FTypedElementUObjectColumn, FTypedElementLabelColumn, FTypedElementLabelHashColumn,
		FIsMegaMeshModifierTag, FMegaMeshLayerNameColumn, FMegaMeshRowParentColumn,
		FMegaMeshReferenceColumn, FMegaMeshModifierTiming, FMegaMeshPriorityColumn,
		FMegaMeshBuildUpToThisLayerColumn, FMegaMeshModifierSortColumn, FParentActorRefColumn,
		FMegaMeshDrawBoundsColumn, FMeshPartitionGroupedClusterColumn, FMeshPartitionModifierEnabledStateColumn>(
			UMegaMeshEditorUISubsystem::Local::SceneMegaMeshesModifiersTableName,
			FTableRegistrationOptions{ .SourceTable = ModifierSourceTable });

	// Holds both layer and cluster rows.
	MegaMeshDefinitionLayerTable = DataStorage.RegisterTable<
		FTypedElementRowReferenceColumn, FIsMeshPartitionGroupingRowTag, FTypedElementLabelColumn,
		FTypedElementLabelHashColumn, FMegaMeshRowParentColumn, FMegaMeshPriorityColumn,
		FMegaMeshLayerNameColumn, FMegaMeshDrawBoundsColumn, FMegaMeshBuildUpToThisLayerColumn,
		FMegaMeshModifierTiming
		>(UMegaMeshEditorUISubsystem::Local::LayerVisibilityTableName);

	CompatibilityDataStorage.RegisterTypeTableAssociation(AMeshPartition::StaticClass(), MegaMeshTable);
	CompatibilityDataStorage.RegisterTypeTableAssociation(UMeshPartitionDefinition::StaticClass(), MegaMeshDefinitionTable);
	CompatibilityDataStorage.RegisterTypeTableAssociation(MeshPartition::UModifierComponent::StaticClass(), MegaMeshModifierTable);
}

void UMegaMeshTedsFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace Editor::DataStorage;

	FHierarchyRegistrationParams Params;
	Params.Name = UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy;
	
	MegaMeshHierarchy = DataStorage.RegisterHierarchy(Params);
}

namespace LocalQueryLogic
{
	using namespace Editor::DataStorage;
	using namespace Editor::DataStorage::Queries;

	void HandlePotentialLayerAdd(IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshReferenceColumn& MeshReference, FMegaMeshLayerNameColumn& LayerNameColumn)
	{
		if (MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(Object.Object); Modifier != nullptr)
		{
			TWeakObjectPtr<AMeshPartition> MegaMeshInstance = MeshReference.Mesh;

			if(MegaMeshInstance.IsValid())
			{
				const FName ResolvedType = Modifier->GetResolvedType();
				const FSoftObjectPath MemberClusterPath = Modifier->HasResolvableCluster() ? Modifier->GetClusterPath() : FSoftObjectPath();
				FString LayerName = ResolvedType.ToString();
				ensure(LayerNameColumn.Name == ResolvedType);

				FString LayerKey = UMegaMeshEditorUISubsystem::Local::GenerateLayerMapKey(LayerNameColumn.Name, *MegaMeshInstance);

				RowHandle LayerRow = Context.LookupMappedRow(UMegaMeshEditorUISubsystem::Local::MegaMeshMappingDomain, FMapKeyView(LayerKey));
				// Note clustered members always go through the deferred (else) pass, which owns cluster-row creation.
				if (MemberClusterPath.IsNull() && Context.IsRowAvailable(LayerRow))
				{
					Context.AddColumn<FMegaMeshRowParentColumn>(Row, FMegaMeshRowParentColumn{ .Parent = LayerRow });
					Context.SetParentRow(Row, LayerRow);

					// Make sure the cluster column is reset to empty
					Context.AddColumn(Row, FMeshPartitionGroupedClusterColumn());

					Context.AddColumns<FTypedElementSyncBackToWorldTag>(Row);

					
					if (Context.HasColumn<FIsMegaMeshActiveInOutlinerTag>(LayerRow))
					{
						Context.AddColumns<FIsMegaMeshActiveInOutlinerTag>(Row);
					}

					FQueryResult Result2 = Context.RunSubquery(0, LayerRow, CreateSubqueryCallbackBinding([Row](ISubqueryContext& SubContext, RowHandle SubqueryRow,
						FTypedElementRowReferenceColumn& RefRow, FMegaMeshRowParentColumn& MegaMeshChildren)
						{
							MegaMeshChildren.ChildrenSet.Add(Row, 0);
							SubContext.AddColumns<FTypedElementSyncBackToWorldTag>(SubqueryRow);
							// The layer's draw-bounds flag is derived from its children, so it needs recomputing
							SubContext.AddColumns<FMeshPartitionDrawBoundsChangedTag>(SubqueryRow);
						}));

				}
				else
				{
					Context.AddColumn(Row, FUnresolvedMegaMeshLayer
						{
							.LayerName = MoveTemp(LayerName),
							.Layer = LayerNameColumn.Name,
							.ClusterPath = MemberClusterPath
						});
				}
			}
		}
	}

	// Remove a modifier row from its parent's ChildrenSet in place and clear its parent.
	void DetachModifierFromLayer(IQueryContext& Context, RowHandle Row, FMegaMeshRowParentColumn& Parent, const bool bModifierRowBeingRemoved)
	{
		if (!Context.IsRowAvailable(Parent.Parent))
		{
			return;
		}

		const RowHandle LayerRow = Parent.Parent;

		Context.RunSubquery(0, LayerRow,
			CreateSubqueryCallbackBinding([Row](ISubqueryContext& SubContext, RowHandle SubqueryRow,
				FTypedElementRowReferenceColumn& RefRow,
				FMegaMeshRowParentColumn& MegaMeshChildren,
				FMegaMeshLayerNameColumn& LayerNameColumn)
			{
				MegaMeshChildren.ChildrenSet.Remove(Row);
				// The parent's draw-bounds flag is derived from its children, so it needs recomputing
				SubContext.AddColumns<FMeshPartitionDrawBoundsChangedTag>(SubqueryRow);
			}));

		Parent.Parent = InvalidRowHandle;
		if (!bModifierRowBeingRemoved)
		{
			Context.SetParentRow(Row, InvalidRowHandle);
			Context.AddColumn(Row, FMeshPartitionGroupedClusterColumn());
			Context.AddColumns<FTypedElementSyncBackToWorldTag>(Row);
		}
	}


	void HandlePotentialLayerAddAndRemoval(IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshReferenceColumn& MeshReference, FMegaMeshLayerNameColumn& LayerNameColumn, FMegaMeshRowParentColumn& Parent)
	{
		DetachModifierFromLayer(Context, Row, Parent, /*bModifierRowBeingRemoved*/ false);
		LocalQueryLogic::HandlePotentialLayerAdd(Context, Row, Object, MeshReference, LayerNameColumn);

		Context.RemoveColumns<FMegaMeshLayerUpdatedTag>(Row);
	}

	void HandleMegaMeshActivationInOutliner(IQueryContext&  Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshRowParentColumn&  Parent)
	{		
		Context.AddColumns<FIsMegaMeshActiveInOutlinerTag>(Parent.Children);
	}


	void HandleMegaMeshDeactivationInOutliner(IQueryContext&  Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshRowParentColumn&  Parent)
	{
		Context.RemoveColumns<FIsMegaMeshActiveInOutlinerTag>(Parent.Children);
	}

}

void UMegaMeshTedsFactory::RegisterQueries(Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace Editor::DataStorage;
	using namespace Editor::DataStorage::Queries;


	DefinitionLayerQueryRO = DataStorage.RegisterQuery(Select()
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.ReadOnly<FTypedElementRowReferenceColumn, FMegaMeshRowParentColumn, FMegaMeshLayerNameColumn, FMegaMeshPriorityColumn>()
		.Where()
		.All<FIsMeshPartitionGroupingRowTag>()
		.Compile()
	);

	DefinitionLayerQueryRW = DataStorage.RegisterQuery(Select()
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.ReadWrite<FTypedElementRowReferenceColumn, FMegaMeshRowParentColumn, FMegaMeshLayerNameColumn, FMegaMeshPriorityColumn>()
		.Where()
		.All<FIsMeshPartitionGroupingRowTag>()
		.Compile()
	);

	DefinitionQuery = DataStorage.RegisterQuery(Select()
		.ReadOnly<FTypedElementUObjectColumn>()
		.Where()
		.All<FIsMegaMeshDefinitionObjectTag>()
		.Compile()
	);

	MegaMeshQuery = DataStorage.RegisterQuery(Select()
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.ReadOnly<FTypedElementUObjectColumn, FMegaMeshRowParentColumn>()
		.Where()
		.All<FIsMegaMeshObjectTag>()
		.Compile()
	);

	ActiveMeshPartitionQuery = DataStorage.RegisterQuery(Select()
		.ReadOnly<FTypedElementUObjectColumn>()
		.Where()
		.All<FIsMegaMeshObjectTag, FIsMegaMeshActiveInOutlinerTag>()
		.Compile()
	);

	MegaMeshQueryRW = DataStorage.RegisterQuery(Select()
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.ReadWrite<FTypedElementUObjectColumn, FMegaMeshRowParentColumn>()
		.Where()
		.All<FIsMegaMeshObjectTag>()
		.Compile()
	);

	UnresolvedRetrievalQuery = DataStorage.RegisterQuery(
		Select()
		.Where()
		.All<FIsMegaMeshModifierTag, FUnresolvedMegaMeshLayer>()
		.Compile());

	MegaMeshModifierQueryRW = DataStorage.RegisterQuery(Select()
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.ReadWrite<FTypedElementUObjectColumn, FMegaMeshReferenceColumn, FMegaMeshRowParentColumn, FMegaMeshModifierTiming>()
		.Where()
		.All<FIsMegaMeshModifierTag>()
		.Compile());

	ActiveLayerQuery = DataStorage.RegisterQuery(
		Select()
		.Where()
		.All<FIsMegaMeshDefinitionLayerTag, FMegaMeshActiveLayerTag>()
		.Compile());

	BoundsFilterObjectQuery = DataStorage.RegisterQuery(
		Select()
		.Where()
		.All<FMegaMeshBoundsFilterSourceTag, FTypedElementUObjectColumn>()
		.Compile());


	DataStorage.RegisterQuery(
		Select(
			TEXT("Detach modifier from old layer and attach to new layer when its type changes."),
			FObserver::OnAdd<FMegaMeshLayerUpdatedTag>(),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshReferenceColumn& MeshReference, FMegaMeshLayerNameColumn& LayerNameColumn, FMegaMeshRowParentColumn& Parent)
			{
				LocalQueryLogic::HandlePotentialLayerAddAndRemoval(Context, Row, Object, MeshReference, LayerNameColumn, Parent);
			})
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMegaMeshModifierTag>()
		.DependsOn()
		.SubQuery(DefinitionLayerQueryRW)
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Detach modifier from its layer when the modifier row is removed."),
			FObserver::OnRemove<FIsMegaMeshModifierTag>(),
			[](IQueryContext& Context, RowHandle Row, FMegaMeshRowParentColumn& Parent)
			{
				LocalQueryLogic::DetachModifierFromLayer(Context, Row, Parent, /*bModifierRowBeingRemoved*/ true);
			})
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMegaMeshModifierTag>()
		.DependsOn()
		.SubQuery(DefinitionLayerQueryRW)
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Ensure the build to settings are reset when a megamesh is added."),
			FObserver::OnAdd<FIsMegaMeshObjectTag>(),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshBuildToStatus& BuildToStatus)
			{
				BuildToStatus.LayerBuildToIndex = UngroupedLayerIndex;
				BuildToStatus.ModiferToBuildTo = InvalidRowHandle;
			})
		.Where()
		.All<FIsMegaMeshObjectTag>()
		.DependsOn()
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Activate Sublayers of a selected megamesh in the outliner"),
			FObserver::OnAdd<FIsMegaMeshActiveInOutlinerTag>(),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, const FMegaMeshRowParentColumn& Parent)
			{
				TArray<RowHandle> LayerRows;
				Parent.ChildrenSet.GetKeys(LayerRows);

				const TArray<RowHandle> LayerChildRows = OutlinerHierarchy::GetChildRows(Context, 0, LayerRows);
				const TArray<RowHandle> ClusterMemberRows = OutlinerHierarchy::GetChildRows(Context, 0, LayerChildRows);

				auto ActivateRows = [&Context](TConstArrayView<RowHandle> Rows)
				{
					for (const RowHandle ActivatedRow : Rows)
					{
						Context.AddColumns<FIsMegaMeshActiveInOutlinerTag>(ActivatedRow);
					}
				};
				ActivateRows(LayerRows);
				ActivateRows(LayerChildRows);
				ActivateRows(ClusterMemberRows);
			})
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMegaMeshObjectTag>()
		.DependsOn()
		.SubQuery(DefinitionLayerQueryRW)
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Activate Sublayers of a selected megamesh in the outliner"),
			FObserver::OnRemove<FIsMegaMeshActiveInOutlinerTag>(),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, const FMegaMeshRowParentColumn& Parent)
			{
				TArray<RowHandle> LayerRows;
				Parent.ChildrenSet.GetKeys(LayerRows);

				const TArray<RowHandle> LayerChildRows = OutlinerHierarchy::GetChildRows(Context, 0, LayerRows);
				const TArray<RowHandle> ClusterMemberRows = OutlinerHierarchy::GetChildRows(Context, 0, LayerChildRows);

				auto DeactivateRows = [&Context](TConstArrayView<RowHandle> Rows)
				{
					for (const RowHandle DeactivatedRow : Rows)
					{
						Context.RemoveColumns<FIsMegaMeshActiveInOutlinerTag>(DeactivatedRow);
					}
				};
				DeactivateRows(LayerRows);
				DeactivateRows(LayerChildRows);
				DeactivateRows(ClusterMemberRows);
			})
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMegaMeshObjectTag>()
		.DependsOn()
		.SubQuery(DefinitionLayerQueryRW)
		.Compile()
	);

	DataStorage.OnUpdateCompleted().AddUObject(this, &UMegaMeshTedsFactory::InvalidateLayerRows);
	DataStorage.OnUpdateCompleted().AddUObject(this, &UMegaMeshTedsFactory::RemoveEmptyLayerRows);
	DataStorage.OnUpdateCompleted().AddUObject(this, &UMegaMeshTedsFactory::ResolveLayerRows);
	DataStorage.OnUpdateCompleted().AddUObject(this, &UMegaMeshTedsFactory::ResolveBoundsFiltering);
	DataStorage.OnUpdateCompleted().AddUObject(this, &UMegaMeshTedsFactory::GenerateModifierSortKeys);
	DataStorage.OnUpdateCompleted().AddUObject(this, &UMegaMeshTedsFactory::RefreshClusterRows);


	DataStorage.RegisterQuery(
		Select(
			TEXT("Update the Build To info in the Builder"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)).SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, const FMegaMeshBuildToStatus& BuildToStatus)
			{
				if (AMeshPartition* MegaMeshInstance = Cast<AMeshPartition>(Object.Object); MegaMeshInstance != nullptr)
				{
					UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(MegaMeshInstance->GetMeshPartitionComponent());
					if (EditorComponent == nullptr)
					{
						return;
					}

					if (Context.IsRowAvailable(BuildToStatus.ModiferToBuildTo))
					{
						FQueryResult Result = Context.RunSubquery(0, BuildToStatus.ModiferToBuildTo, CreateSubqueryCallbackBinding([EditorComponent](ISubqueryContext& Context, RowHandle SubqueryRow,
							const FTypedElementUObjectColumn& Object)
							{
								if (MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(Object.Object); Modifier != nullptr)
								{
									EditorComponent->SetBuildModifierFilterFunction(MeshPartition::FilterHelpers::FilterModifiersByLastModifierToBuild(MeshPartition::FModifierDesc(*Modifier), true));
								}
							}));
					}
					else
					{
						EditorComponent->SetBuildModifierFilterFunction(MeshPartition::FilterHelpers::FilterModifiersByIndexToBuild(BuildToStatus.LayerBuildToIndex, true));
					}
					EditorComponent->ForceRebuildAllSections(MeshPartition::EChangeType::TransientChange);
				}
			})
		.Where()
		.All<FIsMegaMeshObjectTag, FTypedElementSyncBackToWorldTag>()
		.DependsOn()
		.SubQuery(MegaMeshModifierQueryRW)
		.Compile()
	);

	DataStorage.RegisterQuery(
				Select(
					TEXT("Update Mega Mesh Modifier Entries if Required, Phase 1"),
				FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)).SetExecutionMode(EExecutionMode::GameThread),
					[this](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshReferenceColumn& MeshReference, FTypedElementLabelColumn& Label,
						FMegaMeshLayerNameColumn& LayerName, FMegaMeshRowParentColumn& Parent, FMegaMeshPriorityColumn& ModifierPriority, FParentActorRefColumn& ParentActorRef,
						FMeshPartitionGroupedClusterColumn& GroupedCluster)
					{
						if (MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(Object.Object); Modifier != nullptr)
						{
							Label.Label = Modifier->GetName();

							const FName ResolvedType = Modifier->GetResolvedType();
							const double ResolvedPriority = Modifier->GetResolvedPriority();

							bool bNeedsLayerUpdates = false;

							if (ResolvedType != LayerName.Name)
							{
								bNeedsLayerUpdates = true;
								LayerName.Name = ResolvedType;
							}

							// Regroup when the modifier's resolvable cluster no longer matches its parent row
							const FSoftObjectPath EffectiveClusterPath = Modifier->HasResolvableCluster() ? Modifier->GetClusterPath() : FSoftObjectPath();
							if (EffectiveClusterPath != GroupedCluster.ClusterPath)
							{
								bNeedsLayerUpdates = true;
							}

							// If modifier is assigned a controlling Mega Mesh, add tag indicating that state
							if (AMeshPartition* MegaMeshInstance = Modifier->GetAffectedMeshPartition(); MegaMeshInstance != MeshReference.Mesh)
							{
								bNeedsLayerUpdates = true;
								MeshReference.Mesh = MegaMeshInstance;
							}

							if (!Modifier->IsBase())
							{
								Context.AddColumns<FMegaMeshNotHiddenInOutlinerTag>(Row);
							}


							if (bNeedsLayerUpdates && !Modifier->IsBase())
							{
								Context.AddColumns<FMegaMeshLayerUpdatedTag>(Row);
							}

							ParentActorRef.ParentActor = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Modifier->GetOwner()));

							ModifierPriority.Priority = ResolvedPriority;

							bShouldUpdateModifierSortKeys.store(true);
							bShouldResolveBoundsFiltering.store(true);

							if (!EffectiveClusterPath.IsNull())
							{
								// A cluster edit notifies its loaded members, so a member's sync is also the signal that its cluster changed.
								bShouldRefreshClusterRows.store(true);
							}
						}
					}
		)
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FTypedElementSyncFromWorldTag, FIsMegaMeshModifierTag>()
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Mega Mesh Layer Timings"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal)).SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, FMegaMeshRowParentColumn& Parent, FMegaMeshModifierTiming& Timing)
			{
				Timing.InstanceCount = 0;
				Timing.TotalTime = 0;
				Timing.MinTime = 0;
				Timing.MaxTime = 0;

				TArray<RowHandle> ModifierRows;
				Parent.ChildrenSet.GetKeys(ModifierRows);

				// Also add any cluster row's members
				ModifierRows.Append(OutlinerHierarchy::GetChildRows(Context, 1, ModifierRows));

				for (RowHandle ModifierRow : ModifierRows)
				{
					FQueryResult Result = Context.RunSubquery(0, ModifierRow, CreateSubqueryCallbackBinding([&Timing](ISubqueryContext& Context, RowHandle SubqueryRow,
						const FTypedElementUObjectColumn& MegaMeshModifierObject, const FMegaMeshReferenceColumn& MeshRefColumn, const FMegaMeshRowParentColumn&, FMegaMeshModifierTiming& TimingColumn)
						{
							Timing.MaxTime = FMath::Max(Timing.MaxTime, TimingColumn.MaxTime);
						}));
				}

			})
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMeshPartitionGroupingRowTag, FIsMegaMeshActiveInOutlinerTag>()
		.DependsOn()
		.SubQuery(MegaMeshModifierQueryRW)
		.SubQuery(DefinitionLayerQueryRW)
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Mega Mesh Modifier Timings"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)).SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, FMegaMeshRowParentColumn& Parent, FMegaMeshTimingStatistics& Statistics)
			{
				if (AMeshPartition* MegaMesh = Cast<AMeshPartition>(Object.Object); MegaMesh != nullptr)
				{
					if (UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(MegaMesh->GetMeshPartitionComponent()); EditorComponent != nullptr)
					{
						TMap<FSoftObjectPath, MeshPartition::FPerModifierBuildPerfStats> PerModifierTimings;

						auto MergePerfTiming = [&PerModifierTimings](const MeshPartition::FBuildPerfStats& Stats)
							{
								for (TPair< FSoftObjectPath, MeshPartition::FPerModifierBuildPerfStats> Stat : Stats.PerModifierTimings)
								{
									if (PerModifierTimings.Contains(Stat.Key))
									{
										PerModifierTimings[Stat.Key].InstanceCount += Stat.Value.InstanceCount;
										PerModifierTimings[Stat.Key].TotalExecutionTime += Stat.Value.TotalExecutionTime;
										PerModifierTimings[Stat.Key].MinInstanceExecutionTime = FMath::Min(Stat.Value.MinInstanceExecutionTime, PerModifierTimings[Stat.Key].MinInstanceExecutionTime);
										PerModifierTimings[Stat.Key].MaxInstanceExecutionTime = FMath::Max(Stat.Value.MaxInstanceExecutionTime, PerModifierTimings[Stat.Key].MaxInstanceExecutionTime);
									}
									else
									{
										PerModifierTimings.Add(Stat);
									}
								}
							};

						EditorComponent->ForAllPreviewSections([&MergePerfTiming](MeshPartition::APreviewSection* PreviewSection)
							{
								MergePerfTiming(PreviewSection->GetBuildPerfStats());
								return true;
							});

						if (PerModifierTimings.Num() > 0)
						{
							const double ModifierCount = PerModifierTimings.Num();
							double Mean = 0;
							for (TPair< FSoftObjectPath, MeshPartition::FPerModifierBuildPerfStats> ModifierStats : PerModifierTimings)
							{
								Mean += ModifierStats.Value.TotalExecutionTime;
							}
							Statistics.TotalTimeMean = Mean / ModifierCount;

							double StandardDeviation = 0;
							for (TPair< FSoftObjectPath, MeshPartition::FPerModifierBuildPerfStats> ModifierStats : PerModifierTimings)
							{
								StandardDeviation += FMath::Square(ModifierStats.Value.TotalExecutionTime - Statistics.TotalTimeMean);
							}
							Statistics.TotalTimeStandardDeviation = FMath::Sqrt(StandardDeviation / ModifierCount);
						}

						FQueryResult Result = Context.RunSubquery(0, CreateSubqueryCallbackBinding([&PerModifierTimings, MegaMesh](ISubqueryContext& Context, RowHandle SubqueryRow,
							const FTypedElementUObjectColumn& MegaMeshModifierObject, const FMegaMeshReferenceColumn& MeshRefColumn, const FMegaMeshRowParentColumn&, FMegaMeshModifierTiming& TimingColumn)
							{
								FSoftObjectPath KeyPath(MegaMeshModifierObject.Object.Get());

								if (PerModifierTimings.Contains(KeyPath))
								{
									TimingColumn.InstanceCount = PerModifierTimings[KeyPath].InstanceCount;
									TimingColumn.TotalTime = PerModifierTimings[KeyPath].TotalExecutionTime;
									TimingColumn.MinTime = PerModifierTimings[KeyPath].MinInstanceExecutionTime;
									TimingColumn.MaxTime = PerModifierTimings[KeyPath].MaxInstanceExecutionTime;
								}
								else
								{
									TimingColumn.InstanceCount = 0;
									TimingColumn.TotalTime = 0.0;
									TimingColumn.MinTime = 0.0;
									TimingColumn.MaxTime = 0.0;
								}
							}));
					}
				}
			}
		)
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMegaMeshObjectTag, FIsMegaMeshActiveInOutlinerTag>()
		.DependsOn()
		.SubQuery(MegaMeshModifierQueryRW)
		.Compile()
	);

	const QueryHandle ModifierDrawBoundsQueryRW = DataStorage.RegisterQuery(Select()
		.ReadWrite<FTypedElementUObjectColumn, FMegaMeshDrawBoundsColumn>()
		.Where()
		.All<FIsMegaMeshModifierTag>()
		.Compile());

	const QueryHandle LayerDrawBoundsQueryRW = DataStorage.RegisterQuery(Select()
		.ReadWrite<FMegaMeshRowParentColumn, FMegaMeshDrawBoundsColumn>()
		.Where()
		.All<FIsMeshPartitionGroupingRowTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("MeshPartition: Derive grouping row draw-bounds from its children"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FMegaMeshRowParentColumn& HierarchyColumn, FMegaMeshDrawBoundsColumn& GroupDrawBounds)
			{
				TArray<RowHandle> ChildRows;
				HierarchyColumn.ChildrenSet.GetKeys(ChildRows);

				bool bAnyChildVisible = false;
				for (const RowHandle ChildRow : ChildRows)
				{
					// Matches when the child is a modifier row.
					Context.RunSubquery(0, ChildRow, Queries::CreateSubqueryCallbackBinding(
						[&bAnyChildVisible](ISubqueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ChildObjectColumn, const FMegaMeshDrawBoundsColumn& ChildDrawBounds)
						{
							bAnyChildVisible |= ChildDrawBounds.bEnabled;
						}));

					// Matches when the child is a cluster row under a layer.
					Context.RunSubquery(1, ChildRow, Queries::CreateSubqueryCallbackBinding(
						[&bAnyChildVisible](ISubqueryContext& Context, RowHandle Row, const FMegaMeshRowParentColumn& ChildHierarchy, const FMegaMeshDrawBoundsColumn& ChildDrawBounds)
						{
							bAnyChildVisible |= ChildDrawBounds.bEnabled;
						}));
				}

				GroupDrawBounds.bEnabled = bAnyChildVisible;

				// The parent's flag is derived from this one, so it needs recomputing too. The MeshPartition row above a layer has no derived flag.
				if (Context.IsRowAvailable(HierarchyColumn.Parent) && Context.HasColumn<FIsMeshPartitionGroupingRowTag>(HierarchyColumn.Parent))
				{
					Context.AddColumns<FMeshPartitionDrawBoundsChangedTag>(HierarchyColumn.Parent);
				}

				Context.RemoveColumns<FMeshPartitionDrawBoundsChangedTag>(Row);
			}
		)
		.AccessesHierarchy(UMegaMeshEditorUISubsystem::Local::MegaMeshHierarchy)
		.Where()
		.All<FIsMeshPartitionGroupingRowTag, FMeshPartitionDrawBoundsChangedTag>()
		.DependsOn()
		.SubQuery(ModifierDrawBoundsQueryRW)
		.SubQuery(LayerDrawBoundsQueryRW)
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("MeshPartition: Sync modifier draw bounds to world"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn, const FMegaMeshDrawBoundsColumn& ModifierDrawBounds, const FMegaMeshRowParentColumn& ParentColumn)
			{
				if (MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(ObjectColumn.Object.Get()); Modifier != nullptr)
				{
					Modifier->SetDrawBounds(ModifierDrawBounds.bEnabled);
				}

				// The parent's flag is derived from its children, so it needs recomputing
				if (Context.IsRowAvailable(ParentColumn.Parent) && Context.HasColumn<FIsMeshPartitionGroupingRowTag>(ParentColumn.Parent))
				{
					Context.AddColumns<FMeshPartitionDrawBoundsChangedTag>(ParentColumn.Parent);
				}

				Context.RemoveColumns<FMeshPartitionDrawBoundsChangedTag>(Row);
			}
		)
		.Where()
		.All<FIsMegaMeshModifierTag, FMeshPartitionDrawBoundsChangedTag>()
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Recompute affected modifiers when our filter objects change."),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle BaseRow)
			{
				bShouldResolveBoundsFiltering.store(true);
			}
		)
		.Where()
		.All<FTypedElementSyncFromWorldTag, FMegaMeshBoundsFilterSourceTag>()
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Recompute affected modifiers when our filter objects are added to."),
			FObserver::OnAdd<FMegaMeshBoundsFilterSourceTag>(),
			[this](IQueryContext& Context, RowHandle BaseRow)
			{
				bShouldResolveBoundsFiltering.store(true);
			}
		)
		.Where()
		.Compile()
	);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Recompute affected modifiers when our filter objects are removed from."),
			FObserver::OnRemove<FMegaMeshBoundsFilterSourceTag>(),
			[this](IQueryContext& Context, RowHandle BaseRow)
			{
				bShouldResolveBoundsFiltering.store(true);
			}
		)
		.Where()
		.Compile()
	);


	Super::RegisterQueries(DataStorage);
}

void UMegaMeshTedsFactory::RegisterWidgetConstructors(Editor::DataStorage::ICoreProvider& DataStorage,
	Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace Editor::DataStorage::Queries;

	Editor::DataStorage::IUiProvider::FPurposeID DefaultOutlinerLabelID(
		Editor::DataStorage::IUiProvider::FPurposeInfo(
		"SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID());

	Editor::DataStorage::IUiProvider::FPurposeID DefaultOutlinerCellID(
		Editor::DataStorage::IUiProvider::FPurposeInfo(
			"SceneOutliner", "Cell", NAME_None).GeneratePurposeID());

	Editor::DataStorage::IUiProvider::FPurposeID SceneOutlinerHeaderID(
		IUiProvider::FPurposeInfo("SceneOutliner", "Header", NAME_None).GeneratePurposeID());

	Editor::DataStorage::IUiProvider::FPurposeInfo OutlinerPurpose(
		TEXT("MegaMesh"), TEXT("Outliner"), NAME_None,
		Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("MegaMeshOutlinerPurposeDesc", "Purpose for generic Mesh Partition Outliner uses"),
		DefaultOutlinerCellID);

	Editor::DataStorage::IUiProvider::FPurposeInfo HeaderPurpose(
		TEXT("MegaMesh"), TEXT("OutlinerHeader"), NAME_None,
		Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("MegaMeshOutlinerHeaderPurposeDesc", "Purpose for generic Mesh Partition Outliner Header uses"),
		SceneOutlinerHeaderID);

	Editor::DataStorage::IUiProvider::FPurposeInfo LayerNamePurpose(
		TEXT("MegaMesh"), TEXT("Outliner"), TEXT("LayerName"),
		Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("MegaMeshLayerNamePurposeDesc", "Purpose for displaying layer names"),
		DefaultOutlinerLabelID);

	Editor::DataStorage::IUiProvider::FPurposeInfo BuildCostPurpose(
		TEXT("MegaMesh"), TEXT("Outliner"), TEXT("BuildCost"),
		Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("MegaMeshOutlinerModifierPurposeDesc", "Purpose for BuildCost widgets in the Mesh Partition Outliner"),
		OutlinerPurpose.GeneratePurposeID());

	DataStorageUi.RegisterWidgetPurpose(LayerNamePurpose);
	DataStorageUi.RegisterWidgetPurpose(OutlinerPurpose);
	DataStorageUi.RegisterWidgetPurpose(HeaderPurpose);
	DataStorageUi.RegisterWidgetPurpose(BuildCostPurpose);

	DataStorageUi.RegisterWidgetFactory<FNameWidgetHeaderConstructor>(DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FTypedElementLabelColumn>());
	DataStorageUi.RegisterWidgetFactory<FMeshPartitionTypeInfoHeaderConstructor>(DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FTypedElementClassTypeInfoColumn>());
	DataStorageUi.RegisterWidgetFactory<FMeshPartitionTypeInfoCellConstructor>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FTypedElementClassTypeInfoColumn>());

	DataStorageUi.RegisterWidgetFactory<FMegaMeshNameWidgetConstructorDelegator>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FTypedElementLabelColumn>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshLayerNameWidgetConstructor>(DataStorageUi.FindPurpose(LayerNamePurpose.GeneratePurposeID()), TColumn<FTypedElementLabelColumn>() && TColumn<FIsMeshPartitionGroupingRowTag>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshModifierNameWidgetConstructor>(DataStorageUi.FindPurpose(LayerNamePurpose.GeneratePurposeID()), TColumn<FTypedElementLabelColumn>() && TColumn<FIsMegaMeshModifierTag>());

	DataStorageUi.RegisterWidgetFactory<FMegaMeshVisibilityWidgetHeaderConstructor>(
		DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FMegaMeshDrawBoundsColumn>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshVisibilityFlagWidget>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FMegaMeshDrawBoundsColumn>());

	DataStorageUi.RegisterWidgetFactory<FMeshPartitionModifierEnabledStateHeaderConstructor>(
		DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FMeshPartitionModifierEnabledStateColumn>());
	DataStorageUi.RegisterWidgetFactory<FMeshPartitionModifierEnabledStateWidgetConstructor>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FMeshPartitionModifierEnabledStateColumn>());
	
	DataStorageUi.RegisterWidgetFactory<FMegaMeshLayerBuildWidgetHeaderConstructor>(
		DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FMegaMeshBuildUpToThisLayerColumn>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshLayerBuildWidget>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FMegaMeshBuildUpToThisLayerColumn>());
	
	DataStorageUi.RegisterWidgetFactory<MeshPartition::FHierarchyWidget>(DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()), TColumn<FMegaMeshRowParentColumn>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshBuildCostWidgetHeaderConstructor>(
		DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FMegaMeshModifierTiming>());

	DataStorageUi.RegisterWidgetFactory<FMegaMeshBuildCostWidgetConstructorDelegator>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FMegaMeshModifierTiming>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshBuildCostWidgetConstructor>(DataStorageUi.FindPurpose(BuildCostPurpose.GeneratePurposeID()), TColumn<FMegaMeshModifierTiming>() && TColumn<FIsMegaMeshModifierTag>());
	DataStorageUi.RegisterWidgetFactory<FMegaMeshBuildCostAggregateWidgetConstructor>(DataStorageUi.FindPurpose(BuildCostPurpose.GeneratePurposeID()), TColumn<FMegaMeshModifierTiming>() && TColumn<FIsMeshPartitionGroupingRowTag>());

	DataStorageUi.RegisterWidgetFactory<FParentActorWidgetHeaderConstructor>(DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FParentActorRefColumn>());
	DataStorageUi.RegisterWidgetFactory<FParentActorWidgetConstructor>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FParentActorRefColumn>());

	// Revision control status of the row object's package (for modifiers: the owning actor's package).
	// The package reference column is added to object-backed rows by the TedsRevisionControl module.
	DataStorageUi.RegisterWidgetFactory<FMeshPartitionSccStatusHeaderConstructor>(DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FTypedElementPackageReference>());
	DataStorageUi.RegisterWidgetFactory<FMeshPartitionSccStatusWidgetConstructor>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FTypedElementPackageReference>());

	DataStorageUi.RegisterWidgetFactory<FMeshPartitionLayerPriorityHeaderConstructor>(DataStorageUi.FindPurpose(HeaderPurpose.GeneratePurposeID()), TColumn<FMegaMeshPriorityColumn>());
	DataStorageUi.RegisterWidgetFactory<FMeshPartitionLayerPriorityCellConstructor>(DataStorageUi.FindPurpose(OutlinerPurpose.GeneratePurposeID()), TColumn<FMegaMeshPriorityColumn>());

}

void UMegaMeshTedsFactory::RegisterWidgetPurposes(Editor::DataStorage::IUiProvider& DataStorageUi) const
{
}

void UMegaMeshTedsFactory::PreShutdown(Editor::DataStorage::ICoreProvider& DataStorage)
{
#if WITH_EDITOR
	if (UTedsOutlinerWidgetFactory* Factory = DataStorage.FindFactory<UTedsOutlinerWidgetFactory>())
	{
		Factory->UnregisterExternalFilterProvider(FName("MeshPartition"));
	}
#endif

	if (UMeshPartitionEditorSubsystem* EditorSubsystem = UMeshPartitionEditorSubsystem::Get())
	{
		EditorSubsystem->OnMegaMeshChanged().RemoveAll(this);
		EditorSubsystem->OnMeshPartitionDefinitionModified().RemoveAll(this);
	}

	DataStorage.OnUpdateCompleted().RemoveAll(this);

#if WITH_EDITOR
	FEditorDelegates::MapChange.RemoveAll(this);
	FCoreDelegates::OnActorLabelChanged.RemoveAll(this);
#endif
}

AMeshPartition* UMegaMeshTedsFactory::GetActiveMeshPartition(const UWorld& InWorld)
{
	using namespace Editor::DataStorage;

	ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const UMegaMeshTedsFactory* const Factory = DataStorage ? DataStorage->FindFactory<UMegaMeshTedsFactory>() : nullptr;

	if (!Factory)
	{
		return nullptr;
	}

	AMeshPartition* ActiveMeshPartition = nullptr;

	DataStorage->RunQuery(Factory->ActiveMeshPartitionQuery, Queries::CreateDirectQueryCallbackBinding(
		[&InWorld, &ActiveMeshPartition](IDirectQueryContext& InContext, const RowHandle InRow, const FTypedElementUObjectColumn& InObject)
		{
			AMeshPartition* const Candidate = Cast<AMeshPartition>(InObject.Object.Get());

			if (!ActiveMeshPartition && Candidate && (Candidate->GetWorld() == &InWorld))
			{
				ActiveMeshPartition = Candidate;
			}
		}));

	return ActiveMeshPartition;
}

void UMegaMeshTedsFactory::OnMegaMeshChanged(const FOnChangedEventInfo& Info)
{
	bShouldResolveBoundsFiltering.store(true);
}

void UMegaMeshTedsFactory::OnMeshPartitionDefinitionModified(const FName& InMemberName)
{
	if (InMemberName == MeshPartition::UMeshPartitionDefinition::GetModifierTypePrioritiesPropertyName() || InMemberName == NAME_None)
	{
		bShouldInvalidateLayerRows.store(true);
	}
}

void UMegaMeshTedsFactory::InvalidateLayerRows()
{
	if (!bShouldInvalidateLayerRows.exchange(false))
	{
		return;
	}

	using namespace Editor::DataStorage;
	ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return;
	}

	// Layer rows are being rebuilt from scratch, so the modifier sort keys attached to them need regenerating too.
	bShouldUpdateModifierSortKeys.store(true);

	FRowHandleArray LayerRows;
	DataStorage->RunQuery(DefinitionLayerQueryRO, Queries::CreateDirectQueryCallbackBinding(
		[&LayerRows](IDirectQueryContext& Context, const RowHandle* Rows)
		{
			LayerRows.Append(FRowHandleArrayView(Rows, Context.GetRowCount(), FRowHandleArrayView::EFlags::IsUnique));
		}));

	for (const RowHandle LayerRow : LayerRows.GetRows())
	{
		if (!DataStorage->IsRowAvailable(LayerRow))
		{
			continue;
		}

		FMegaMeshRowParentColumn* const LayerParentColumn = DataStorage->GetColumn<FMegaMeshRowParentColumn>(LayerRow);
		if (!LayerParentColumn)
		{
			continue;
		}

		// Detach each child modifier and mark it unresolved so ResolveLayerRows re-groups it under the correct layer.
		TArray<RowHandle> ChildModifierRows;
		for (const TPair<RowHandle, int32>& Child : LayerParentColumn->ChildrenSet)
		{
			ChildModifierRows.Add(Child.Key);
		}

		for (const RowHandle ModifierRow : ChildModifierRows)
		{
			if (!DataStorage->IsRowAvailable(ModifierRow))
			{
				continue;
			}

			// Cluster rows get detached and removed via their own top-level iteration (as layer rows); skip them here.
			if (OutlinerHierarchy::IsClusterRow(*DataStorage, ModifierRow))
			{
				continue;
			}

			// Re-queue the modifier under its own resolved (cluster-aware) layer rather than the layer row's name;
			// the modifier's layer assignment is authoritative. When the modifier object isn't
			// available, fall back to the row's existing name column rather than the layer row's
			// name, which can be a display label (e.g. "Unassigned Modifiers").
			TOptional<FName> AssignedLayerName;
			FSoftObjectPath ClusterPath;
			if (const FTypedElementUObjectColumn* const ModifierObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(ModifierRow))
			{
				if (const MeshPartition::UModifierComponent* const Modifier = Cast<MeshPartition::UModifierComponent>(ModifierObjectColumn->Object.Get()))
				{
					AssignedLayerName = Modifier->GetResolvedType();
					if (Modifier->HasResolvableCluster())
					{
						ClusterPath = Modifier->GetClusterPath();
					}
				}
			}

			FMegaMeshLayerNameColumn* const ModifierLayerColumn = DataStorage->GetColumn<FMegaMeshLayerNameColumn>(ModifierRow);
			if (!AssignedLayerName.IsSet())
			{
				AssignedLayerName = ModifierLayerColumn ? ModifierLayerColumn->Name : NAME_None;
			}

			// Keep the TEDS name column in sync with the modifier's layer.
			if (ModifierLayerColumn)
			{
				ModifierLayerColumn->Name = AssignedLayerName.GetValue();
			}

			if (FUnresolvedMegaMeshLayer* const UnresolvedLayerColumn = DataStorage->GetColumn<FUnresolvedMegaMeshLayer>(ModifierRow))
			{
				// Refresh a pending unresolved column so it doesn't resolve against a stale layer name.
				UnresolvedLayerColumn->LayerName = AssignedLayerName.GetValue().ToString();
				UnresolvedLayerColumn->Layer = AssignedLayerName.GetValue();
				UnresolvedLayerColumn->ClusterPath = ClusterPath;
			}
			else
			{
				DataStorage->AddColumn(ModifierRow, FUnresolvedMegaMeshLayer{ .LayerName = AssignedLayerName.GetValue().ToString(), .Layer = AssignedLayerName.GetValue(), .ClusterPath = ClusterPath });
			}

			FMegaMeshRowParentColumn* const ModifierParent = DataStorage->GetColumn<FMegaMeshRowParentColumn>(ModifierRow);
			if (ModifierParent)
			{
				ModifierParent->Parent = InvalidRowHandle;
			}
			DataStorage->SetParentRow(MegaMeshHierarchy, ModifierRow, InvalidRowHandle);
			DataStorage->AddColumn(ModifierRow, FMeshPartitionGroupedClusterColumn());
			DataStorage->AddColumns<FTypedElementSyncBackToWorldTag>(ModifierRow);
		}

		// Detach the layer row from its parent mesh row.
		if (DataStorage->IsRowAvailable(LayerParentColumn->Parent))
		{
			FMegaMeshRowParentColumn* const MeshHierarchy = DataStorage->GetColumn<FMegaMeshRowParentColumn>(LayerParentColumn->Parent);
			if (MeshHierarchy)
			{
				MeshHierarchy->ChildrenSet.Remove(LayerRow);
				DataStorage->AddColumns<FTypedElementSyncBackToWorldTag>(LayerParentColumn->Parent);
			}
		}

		DataStorage->RemoveRow(LayerRow);
	}
}

void UMegaMeshTedsFactory::OnActorLabelChanged(AActor* InActor)
{
	// A cluster row is labelled from its cluster actor, so a rename has to be pushed onto the row.
	if (Cast<MeshPartition::AMeshPartitionCluster>(InActor) != nullptr)
	{
		bShouldRefreshClusterRows.store(true);
	}
}

static FString GetClusterRowLabel(const MeshPartition::UModifierComponent& InModifier)
{
	if (const MeshPartition::AMeshPartitionCluster* ClusterActor = InModifier.GetLoadedCluster())
	{
		return ClusterActor->GetActorLabel();
	}

	if (const UWorld* ModifierWorld = InModifier.GetWorld())
	{
		if (UWorldPartition* WorldPartition = ModifierWorld->GetWorldPartition())
		{
			if (const FWorldPartitionActorDescInstance* DescInstance = WorldPartition->GetActorDescInstanceByPath(InModifier.GetClusterPath()))
			{
				return DescInstance->GetActorLabelOrName().ToString();
			}
		}
	}

	return LOCTEXT("ClusterRowFallbackLabel", "Cluster").ToString();
}

void UMegaMeshTedsFactory::RefreshClusterRows()
{
	using namespace Editor::DataStorage;

	if (!bShouldRefreshClusterRows.exchange(false))
	{
		return;
	}

	ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return;
	}

	// Cluster rows are grouping rows, so this query reaches them.
	FRowHandleArray GroupRows;
	DataStorage->RunQuery(DefinitionLayerQueryRO, Queries::CreateDirectQueryCallbackBinding(
		[&GroupRows](IDirectQueryContext& Context, const RowHandle* Rows)
		{
			GroupRows.Append(FRowHandleArrayView(Rows, Context.GetRowCount(), FRowHandleArrayView::EFlags::IsUnique));
		}));

	for (const RowHandle ClusterRow : GroupRows.GetRows())
	{
		FMeshPartitionClusterRowColumn* const ClusterColumn = DataStorage->GetColumn<FMeshPartitionClusterRowColumn>(ClusterRow);
		if (ClusterColumn == nullptr)
		{
			continue;
		}

		// Refresh clusters from loaded modifiers, if any (if nothing was loaded, nothing to refresh)
		const MeshPartition::UModifierComponent* const Member = OutlinerHierarchy::FindClusterRowMember(*DataStorage, ClusterRow);
		if (Member == nullptr)
		{
			continue;
		}

		bool bRowChanged = false;

		FString ClusterLabel = GetClusterRowLabel(*Member);
		FTypedElementLabelColumn* const LabelColumn = DataStorage->GetColumn<FTypedElementLabelColumn>(ClusterRow);
		if (LabelColumn != nullptr && LabelColumn->Label != ClusterLabel)
		{
			LabelColumn->Label = MoveTemp(ClusterLabel);
			bRowChanged = true;
		}

		const double SubPriority = Member->GetResolvedPriority();
		if (ClusterColumn->SubPriority != SubPriority)
		{
			ClusterColumn->SubPriority = SubPriority;
			bRowChanged = true;
		}

		if (bRowChanged)
		{
			DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(ClusterRow);
		}
	}
}

void UMegaMeshTedsFactory::GenerateModifierSortKeys()
{
	using namespace UE::Editor::DataStorage;

	if (!bShouldUpdateModifierSortKeys.exchange(false))
	{
		return;
	}

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	FRowHandleArray ModifierRows;
	DataStorage->RunQuery(MegaMeshModifierQueryRW, Queries::CreateDirectQueryCallbackBinding(
		[&ModifierRows](IDirectQueryContext& Context, const RowHandle* Rows)
		{
			ModifierRows.Append(FRowHandleArrayView(Rows, Context.GetRowCount(), FRowHandleArrayView::EFlags::IsUnique));
		}));

	TMap<TWeakObjectPtr<AMeshPartition>, TArray<RowHandle>> ModifiersPerMegaMesh;

	for (RowHandle ModifierRow : ModifierRows.GetRows())
	{
		FMegaMeshReferenceColumn* RefColumn = DataStorage->GetColumn<FMegaMeshReferenceColumn>(ModifierRow);
		if (RefColumn && RefColumn->Mesh.IsValid() )
		{
			ModifiersPerMegaMesh.FindOrAdd(RefColumn->Mesh).Add(ModifierRow);
		}
	}

	for (TTuple< TWeakObjectPtr<AMeshPartition>, TArray<RowHandle> > MapEntry : ModifiersPerMegaMesh)
	{
		UMeshPartitionDefinition* Definition = MapEntry.Key.Get()->GetMeshPartitionDefinition();

		TArray<FModifierDesc> ModifierDescriptors;
		TMap<FSoftObjectPath, UModifierComponent*> DescriptorToModifier;

		for (RowHandle ModifierRow : MapEntry.Value)
		{
			FTypedElementUObjectColumn* Object = DataStorage->GetColumn<FTypedElementUObjectColumn>(ModifierRow);
			if (UModifierComponent* Modifier = Cast<UModifierComponent>(Object->Object); Modifier != nullptr)
			{
				const FModifierDesc Descriptor(*Modifier);
				ModifierDescriptors.Add(Descriptor);			
				DescriptorToModifier.Add(Descriptor.ModifierPath, Modifier);
			}
		}

		if (Definition)
		{
			SortModifierDescriptors(Definition->GetModifierTypePriorities(), ModifierDescriptors);
		}
		else
		{
			SortModifierDescriptors(TConstArrayView<FName>(), ModifierDescriptors);
		}
		
		TSet<RowHandle> SortedClusterRows;

		TArray<FModifierDesc>::TConstIterator Iterator = ModifierDescriptors.CreateConstIterator();
		while (Iterator)
		{
			UModifierComponent* Modifier = *DescriptorToModifier.Find(Iterator->ModifierPath);
			RowHandle ModifierRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Modifier));

			FMegaMeshModifierSortColumn* SortColumn = DataStorage->GetColumn<FMegaMeshModifierSortColumn>(ModifierRow);
			if (SortColumn)
			{
				SortColumn->SortKey = Iterator.GetIndex();
			}

			// A cluster row sorts where its first member sorts
			if (const FMegaMeshRowParentColumn* MemberParent = DataStorage->GetColumn<FMegaMeshRowParentColumn>(ModifierRow))
			{
				if (DataStorage->IsRowAvailable(MemberParent->Parent)
					&& OutlinerHierarchy::IsClusterRow(*DataStorage, MemberParent->Parent)
					&& !SortedClusterRows.Contains(MemberParent->Parent))
				{
					SortedClusterRows.Add(MemberParent->Parent);
					DataStorage->AddColumn(MemberParent->Parent, FMegaMeshModifierSortColumn{ .SortKey = uint32(Iterator.GetIndex()) });
				}
			}
			Iterator++;
		}

	}
}

void UMegaMeshTedsFactory::ResolveBoundsFiltering()
{
	using namespace Editor::DataStorage;
	using namespace Editor::DataStorage::Queries;

	if (!bShouldResolveBoundsFiltering.exchange(false))
	{
		return;
	}

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);


	TArray<RowHandle> MegaMeshRows;
	TArray<RowHandle> ModifierRows;
	RowHandle BoundsFilterObjectRow = InvalidRowHandle;

	DataStorage->RunQuery(MegaMeshQuery,
		CreateDirectQueryCallbackBinding(
			[&MegaMeshRows](IDirectQueryContext& Context, RowHandle Row)
			{
				MegaMeshRows.Add(Row);
			})
	);

	DataStorage->RunQuery(MegaMeshModifierQueryRW,
		CreateDirectQueryCallbackBinding(
			[&ModifierRows](IDirectQueryContext& Context, RowHandle Row)
			{
				ModifierRows.Add(Row);
			})
	);

	for (RowHandle ModifierRow : ModifierRows)
	{
		DataStorage->RemoveColumns<FMegaMeshAffectsFilterBounds>(ModifierRow);
	}

	DataStorage->RunQuery(BoundsFilterObjectQuery,
		CreateDirectQueryCallbackBinding(
			[&BoundsFilterObjectRow](IDirectQueryContext& Context, RowHandle Row)
			{
				BoundsFilterObjectRow = Row;
			})
	);

	FBox TargetBounds;
	bool bHasBounds = false;

	if (BoundsFilterObjectRow != InvalidRowHandle)
	{
		FTypedElementUObjectColumn* ObjCol = DataStorage->GetColumn<FTypedElementUObjectColumn>(BoundsFilterObjectRow);
		if (ObjCol)
		{
			if (AActor* Actor = Cast<AActor>(ObjCol->Object); Actor != nullptr)
			{
				TargetBounds = Actor->GetComponentsBoundingBox();
				bHasBounds = true;
			}
			
		}
	}

	if (bHasBounds)
	{
		for (RowHandle MegaMeshRow : MegaMeshRows)
		{
			FTypedElementUObjectColumn* ObjectCol = DataStorage->GetColumn<FTypedElementUObjectColumn>(MegaMeshRow);
			if (!ObjectCol)
			{
				continue;
			}
			if (AMeshPartition* MegaMesh = Cast<AMeshPartition>(ObjectCol->Object); MegaMesh != nullptr)
			{
				UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(MegaMesh->GetMeshPartitionComponent());
				if (!EditorComponent)
				{
					continue;
				}

				TArray<UModifierComponent*> AffectingModifiers;
				TArray<FBox> BoundsToCheck;
				BoundsToCheck.Add(TargetBounds);
				EditorComponent->GetModifiersAffectingBounds(AffectingModifiers, BoundsToCheck);

				for (UModifierComponent* Modifier : AffectingModifiers)
				{
					if (Modifier->IsBase())
					{
						continue;
					}

					RowHandle ModifierRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Modifier));
					if (ModifierRow != InvalidRowHandle)
					{
						DataStorage->AddColumn<FMegaMeshAffectsFilterBounds>(ModifierRow);
					}
				}
			}
		}
	}
}

void UMegaMeshTedsFactory::RemoveEmptyLayerRows()
{
	using namespace Editor::DataStorage;
	ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	// Collect grouping rows with empty ChildrenSets. Emptied cluster rows go too; ResolveLayerRows recreates clusters when needed
	FRowHandleArray EmptyGroupRows;
	DataStorage->RunQuery(DefinitionLayerQueryRO, Queries::CreateDirectQueryCallbackBinding(
		[DataStorage, &EmptyGroupRows](IDirectQueryContext& Context, const RowHandle* Rows)
		{
			const FRowHandleArrayView AllLayers(Rows, Context.GetRowCount(), FRowHandleArrayView::EFlags::IsUnique);
			for (const RowHandle LayerRow : AllLayers)
			{
				const FMegaMeshRowParentColumn* HierarchyColumn = DataStorage->GetColumn<FMegaMeshRowParentColumn>(LayerRow);
				if (HierarchyColumn && HierarchyColumn->ChildrenSet.IsEmpty())
				{
					EmptyGroupRows.Add(LayerRow);
				}
			}
		}));

	for (const RowHandle EmptyRow : EmptyGroupRows.GetRows())
	{
		// Remove the row from its parent's ChildrenSet: the mesh row for a layer, the layer row for a cluster.
		const FMegaMeshRowParentColumn* EmptyRowParent = DataStorage->GetColumn<FMegaMeshRowParentColumn>(EmptyRow);
		if (EmptyRowParent && DataStorage->IsRowAvailable(EmptyRowParent->Parent))
		{
			const RowHandle ParentRow = EmptyRowParent->Parent;
			FMegaMeshRowParentColumn* ParentHierarchy = DataStorage->GetColumn<FMegaMeshRowParentColumn>(ParentRow);
			if (ParentHierarchy)
			{
				ParentHierarchy->ChildrenSet.Remove(EmptyRow);
				DataStorage->AddColumns<FTypedElementSyncBackToWorldTag>(ParentRow);

				// A layer's draw-bounds flag is derived from its children, so it needs recomputing when an emptied cluster row leaves
				if (DataStorage->HasColumns<FIsMeshPartitionGroupingRowTag>(ParentRow))
				{
					DataStorage->AddColumns<FMeshPartitionDrawBoundsChangedTag>(ParentRow);
				}
			}
		}
		DataStorage->RemoveRow(EmptyRow);
	}
}

void UMegaMeshTedsFactory::ResolveLayerRows()
{
	using namespace Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	FRowHandleArray UnresolvedRows;
	// Pull all unresolved rows out of TEDS as the context can't directly manipulate them. This is akin to not being allowed to modify an array while iterating over it.
	DataStorage->RunQuery(UnresolvedRetrievalQuery, Queries::CreateDirectQueryCallbackBinding(
		[&UnresolvedRows](IDirectQueryContext& Context, const RowHandle* Rows)
		{
			UnresolvedRows.Append(FRowHandleArrayView(Rows, Context.GetRowCount(), FRowHandleArrayView::EFlags::IsUnique));
		}));

	for (RowHandle ComponentRow : UnresolvedRows.GetRows())
	{
		if (const FUnresolvedMegaMeshLayer* UnresolvedLayer = DataStorage->GetColumn<FUnresolvedMegaMeshLayer>(ComponentRow))
		{
			FString LayerKey = "";
			RowHandle ParentRow = InvalidRowHandle;
			FName LayerName = UnresolvedLayer->Layer;
			uint32 LayerStackIndex = 0;
			const FSoftObjectPath ClusterPath = UnresolvedLayer->ClusterPath;
			FString ClusterLabel;
			double ClusterSubPriority = 0.0;

			if (FTypedElementUObjectColumn* Object = DataStorage->GetColumn<FTypedElementUObjectColumn>(ComponentRow))
			{
				if (MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(Object->Object); Modifier != nullptr)
				{
					if (FMegaMeshReferenceColumn* MeshRef = DataStorage->GetColumn<FMegaMeshReferenceColumn>(ComponentRow))
					{
						TWeakObjectPtr<AMeshPartition> MegaMeshInstance = MeshRef->Mesh;

						if (MegaMeshInstance.IsValid())
						{
							ParentRow = DataStorage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(MegaMeshInstance.Get())); // Actors are automatically registered in TEDS Mapping Table.
							if (!DataStorage->IsRowAvailable(ParentRow))
							{
								// Parent has been deleted so move on to the next ColumnRow.
								continue;
							}

							// If there is no EditorComponent, fall back to ungrouped. If one is set later, the per-tick update processor will detect the change and
							// re-sort the modifier into the correct layer.
							const UMeshPartitionEditorComponent* const EditorComponent = Cast<UMeshPartitionEditorComponent>(MegaMeshInstance->GetMeshPartitionComponent());
							LayerStackIndex = EditorComponent ? EditorComponent->GetModifierLayerIndex(UnresolvedLayer->Layer) : UngroupedLayerIndex;

							if (LayerStackIndex == UngroupedLayerIndex)
							{
								LayerName = TEXT("Unassigned Modifiers");
							}
							LayerKey = UMegaMeshEditorUISubsystem::Local::GenerateLayerMapKey(LayerStackIndex, *MegaMeshInstance);

							if (!ClusterPath.IsNull())
							{
								ClusterLabel = GetClusterRowLabel(*Modifier);
								ClusterSubPriority = Modifier->GetResolvedPriority();
							}
						}
					}
				}
			}

			 

			// Nothing above resolved, so no usable LayerKey; skip and let it resolve in a future cycle.
			if (LayerKey.IsEmpty() || !DataStorage->IsRowAvailable(ParentRow))
			{
				continue;
			}

			// First check if it's not already added as that could have happened in a previous iteration of this loop.
			RowHandle LayerRow = DataStorage->LookupMappedRow(UMegaMeshEditorUISubsystem::Local::MegaMeshMappingDomain, FMapKeyView(LayerKey));
			if (DataStorage->IsRowAvailable(LayerRow))
			{
				// Layer row already exists, reuse it.
			}
			else if (LayerRow != InvalidRowHandle)
			{
				// A mapping exists but the row is no longer available (deleted by
				// RemoveEmptyLayerRows, with mapping cleanup deferred). Skip this
				// modifier and let it resolve on the next cycle when the stale
				// mapping has been cleaned up.
				continue;
			}
			else
			{

				

				LayerRow = DataStorage->AddRow(MegaMeshDefinitionLayerTable);

				DataStorage->AddColumns<FIsMegaMeshDefinitionLayerTag>(LayerRow);
				DataStorage->AddColumn(LayerRow, FTypedElementLabelColumn{ .Label = LayerName.ToString() });
				DataStorage->AddColumn(LayerRow, FMegaMeshLayerNameColumn{ .Name = LayerName });
				DataStorage->AddColumn(LayerRow, FTypedElementRowReferenceColumn{ .Row = ParentRow });
				DataStorage->AddColumn(LayerRow, FMegaMeshRowParentColumn{ .Parent = ParentRow });
				DataStorage->SetParentRow(MegaMeshHierarchy, LayerRow, ParentRow);
				DataStorage->AddColumn(LayerRow, FMegaMeshPriorityColumn{ .Priority = LayerStackIndex });
				DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(LayerRow);

				if (DataStorage->HasColumns<FIsMegaMeshActiveInOutlinerTag>(ParentRow))
				{
					DataStorage->AddColumns<FIsMegaMeshActiveInOutlinerTag>(LayerRow);
				}

				// These can be stored in FUnresolvedMegaMeshLayer or the data can be retrieved again.
				//Context.AddColumn(LayerRow, MoveTemp(LayerHierarchyData));

				FMegaMeshRowParentColumn* MeshHierarchyData = DataStorage->GetColumn< FMegaMeshRowParentColumn>(ParentRow);
				if (MeshHierarchyData != nullptr)
				{
					MeshHierarchyData->ChildrenSet.Add(LayerRow, 0);
					DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(ParentRow);

				}

				FTedsOutlinerContextMenuColumn PlaceholderSection;

				if (LayerStackIndex != UngroupedLayerIndex)
				{
					PlaceholderSection.OnCreateContextMenu = MakeShared<FTedsOutlinerContextMenuDelegate>();
					PlaceholderSection.OnCreateContextMenu->BindLambda([LayerRow, LayerName](UToolMenu* ToolMenu, SSceneOutliner& SceneOutliner)
						{
							ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
							if (DataStorage == nullptr)
							{
								return;
							}

							FToolMenuSection& Section = ToolMenu->AddSection("Layer Actions", LOCTEXT("LayerActionsTitle", "Layer Actions"));
							Section.AddMenuEntry
							(
								"LayerActionMakeActiveLayer",
								LOCTEXT("LayerActionMakeActive_Title", "Make Layer Active"),
								LOCTEXT("LayerActionMakeActive_ToolTip", "Make the selected layer active, assign newly created modifiers with place modifier tool to this layer."),
								FSlateIcon(),
								FUIAction
								(
									FExecuteAction::CreateLambda([LayerRow, LayerName, DataStorage]()
										{
											const UMegaMeshTedsFactory* Factory = DataStorage->FindFactory<UMegaMeshTedsFactory>();
											if (!Factory)
											{
												return;
											}

											RowHandle PreviousActiveLayer = InvalidRowHandle;
											DataStorage->RunQuery(Factory->ActiveLayerQuery, Queries::CreateDirectQueryCallbackBinding(
												[&PreviousActiveLayer](IDirectQueryContext& Context, const RowHandle Row)
												{
													ensure(PreviousActiveLayer == InvalidRowHandle);
													PreviousActiveLayer = Row;
												}));

											if (PreviousActiveLayer != InvalidRowHandle)
											{
												DataStorage->RemoveColumn<FMegaMeshActiveLayerTag>(PreviousActiveLayer);
											}
											DataStorage->AddColumns<FMegaMeshActiveLayerTag>(LayerRow);
										}),

									FCanExecuteAction::CreateLambda([LayerRow, LayerName, DataStorage]() -> bool
										{
											return !DataStorage->HasColumns<FMegaMeshActiveLayerTag>(LayerRow);
										})
								)
							);
						});

					DataStorage->AddColumn(LayerRow, MoveTemp(PlaceholderSection));
				}

				// Don't forget the register the layer for retrieval in the future. Also, don't worry about deleting this, if the row gets deleted then the mapping
				// will be deleted automatically as well.
				DataStorage->MapRow(UMegaMeshEditorUISubsystem::Local::MegaMeshMappingDomain, FMapKey(LayerKey), LayerRow);
			}

			// If modifier is clustered, set up the cluster row as its parent row
			RowHandle MemberParentRow = LayerRow;
			if (!ClusterPath.IsNull())
			{
				const FString ClusterKey = UMegaMeshEditorUISubsystem::Local::GenerateClusterMapKey(LayerKey, ClusterPath);
				RowHandle ClusterRow = DataStorage->LookupMappedRow(UMegaMeshEditorUISubsystem::Local::MegaMeshMappingDomain, FMapKeyView(ClusterKey));
				if (DataStorage->IsRowAvailable(ClusterRow))
				{
					// Cluster row already exists, reuse it
				}
				else if (ClusterRow != InvalidRowHandle)
				{
					// Stale mapping pending cleanup, resolve it on a later cycle
					continue;
				}
				else
				{
					ClusterRow = DataStorage->AddRow(MegaMeshDefinitionLayerTable);

					DataStorage->AddColumn(ClusterRow, FTypedElementLabelColumn{ .Label = ClusterLabel });
					DataStorage->AddColumn(ClusterRow, FMegaMeshLayerNameColumn{ .Name = LayerName });
					DataStorage->AddColumn(ClusterRow, FTypedElementRowReferenceColumn{ .Row = LayerRow });
					DataStorage->AddColumn(ClusterRow, FMegaMeshRowParentColumn{ .Parent = LayerRow });
					DataStorage->AddColumn(ClusterRow, FMegaMeshPriorityColumn{ .Priority = LayerStackIndex });
					DataStorage->AddColumn(ClusterRow, FMeshPartitionClusterRowColumn{ .ClusterPath = ClusterPath, .SubPriority = ClusterSubPriority });
					DataStorage->SetParentRow(MegaMeshHierarchy, ClusterRow, LayerRow);
					DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(ClusterRow);

					if (DataStorage->HasColumns<FIsMegaMeshActiveInOutlinerTag>(LayerRow))
					{
						DataStorage->AddColumns<FIsMegaMeshActiveInOutlinerTag>(ClusterRow);
					}

					if (FMegaMeshRowParentColumn* LayerHierarchyData = DataStorage->GetColumn<FMegaMeshRowParentColumn>(LayerRow))
					{
						LayerHierarchyData->ChildrenSet.Add(ClusterRow, 0);
						DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(LayerRow);
					}

					DataStorage->MapRow(UMegaMeshEditorUISubsystem::Local::MegaMeshMappingDomain, FMapKey(ClusterKey), ClusterRow);
				}
				MemberParentRow = ClusterRow;

				// A cluster row's sort key comes from its members, so it must be generated again now that this member is under it
				bShouldUpdateModifierSortKeys.store(true);
			}

			DataStorage->AddColumn(ComponentRow, FTypedElementRowReferenceColumn{ .Row = MemberParentRow });

			if (DataStorage->HasColumns<FIsMegaMeshActiveInOutlinerTag>(MemberParentRow))
			{
				DataStorage->AddColumns<FIsMegaMeshActiveInOutlinerTag>(ComponentRow);
			}

			FMegaMeshRowParentColumn* ParentHierarchyData = DataStorage->GetColumn< FMegaMeshRowParentColumn>(MemberParentRow);
			if (ParentHierarchyData != nullptr)
			{
				ParentHierarchyData->ChildrenSet.Add(ComponentRow, 0);
			}
			DataStorage->AddColumn(ComponentRow, FMegaMeshRowParentColumn{ .Parent = MemberParentRow });
			DataStorage->AddColumn(ComponentRow, FMeshPartitionGroupedClusterColumn{ .ClusterPath = ClusterPath });
			DataStorage->SetParentRow(MegaMeshHierarchy, ComponentRow, MemberParentRow);
			DataStorage->AddColumn<FTypedElementSyncBackToWorldTag>(ComponentRow);
			DataStorage->RemoveColumns<FUnresolvedMegaMeshLayer>(ComponentRow);

			// The parent's draw-bounds flag is derived from its children, so it needs recomputing
			DataStorage->AddColumn<FMeshPartitionDrawBoundsChangedTag>(MemberParentRow);
		}
	}

}

void UMegaMeshTedsFactory::CleanMegaMeshRows(uint32 MapFlags)
{
	using namespace Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	// This factory creates every grouping row, so it removes them all here.
	DataStorage->RemoveAllRowsWith<FIsMeshPartitionGroupingRowTag>();
}
}
#undef LOCTEXT_NAMESPACE
