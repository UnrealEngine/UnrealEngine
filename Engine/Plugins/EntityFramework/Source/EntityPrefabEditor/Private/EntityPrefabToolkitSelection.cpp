// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabToolkit.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "Columns/EntityIdentificationColumns.h" // FEntityTag
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "EditorModeManager.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Blueprint.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "PropertyEditorModule.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphSubobjectEditorUtil.h"
#include "SceneGraphUtil.h"
#include "SSubobjectEditor.h"
#include "SubobjectData.h"
#include "TedsEditorCompatibility/Public/Factories/TedsEditorHierarchyFactory.h"
#include "TransformEntityComponent.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"
#include "Widgets/Text/STextBlock.h"

namespace EntityPrefabToolkitLocals
{
	TAutoConsoleVariable<bool> CVarUseMultiSelectInEntityPrefabEditor(
		TEXT("EntityEditor.AllowMultiSelectInPrefabEditor"),
		true,
		TEXT("If true, allows the entity editor for prefab assets to use multiple selection."));

	bool HaveSingleElementSelection(const TArray<TWeakObjectPtr<verse::entity>>& Selection)
	{
		return Selection.Num() == 1 && Selection[0].IsValid();
	}

	bool ComponentsHaveCommonEntity(const TArray<TWeakObjectPtr<verse::component>>& Selection, verse::entity*& OutCommonEntity)
	{
		OutCommonEntity = nullptr;

		for (const TWeakObjectPtr<verse::component>& WeakComponentPtr : Selection)
		{
			if (!WeakComponentPtr.IsValid())
			{
				OutCommonEntity = nullptr;
				return false;
			}

			if (const TStrongObjectPtr<const verse::component> Component = WeakComponentPtr.Pin())
			{
				verse::entity* const Entity = Component->GetEntity();
				if (OutCommonEntity && Entity != OutCommonEntity)
				{
					OutCommonEntity = nullptr;
					return false;
				}
				OutCommonEntity = Entity;
			}
		}
		return (OutCommonEntity != nullptr);
	}
}

void FEntityPrefabToolkit::SelectEntity(const verse::entity* Entity, ESelectionType SelectionType)
{
	FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
	SelectEntities(Handle.IsSet() ? MakeArrayView(&Handle, 1) : TArrayView<FTypedElementHandle>(), SelectionType);
}

void FEntityPrefabToolkit::SelectEntities(TArrayView<FTypedElementHandle> EntityHandles, ESelectionType SelectionType)
{
	if (UTypedElementSelectionSet* SelectionSet = GetEditorModeManager().GetEditorSelectionSet())
	{
		FTypedElementSelectionOptions Options;
		Options.SetNameForTEDSIntegration(GetTEDSSelectionSetName());

		if (EntityHandles.IsEmpty())
		{
			SelectionSet->ClearSelection(Options);
			return;
		}

		if (EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool())
		{
			switch (SelectionType)
			{
			case ESelectionType::Append:
				SelectionSet->SelectElements(EntityHandles, Options);
				break;
			case ESelectionType::Replace:
				SelectionSet->SetSelection(EntityHandles, Options);
				break;
			case ESelectionType::Toggle:
				{
					TArray<FTypedElementHandle> SelectHandles;
					TArray<FTypedElementHandle> DeselectHandles;
					
					FTypedElementIsSelectedOptions IsSelectedOptions;
					IsSelectedOptions.SetNameForTEDSIntegration(GetTEDSSelectionSetName());
					for (const FTypedElementHandle& Handle : EntityHandles)
					{
						if (Handle)
						{
							if (SelectionSet->IsElementSelected(Handle, IsSelectedOptions))
							{
								DeselectHandles.Add(Handle);
							}
							else
							{
								SelectHandles.Add(Handle);
							}
						}
					}

					SelectionSet->DeselectElements(DeselectHandles, Options);
					SelectionSet->SelectElements(SelectHandles, Options);
				}
				break;
			default:
				checkf(false, TEXT("Invalid input."));
				break;
			}
		}
		else
		{
			switch (SelectionType)
			{
			case ESelectionType::Append:
			case ESelectionType::Replace:
				SelectionSet->SetSelection(EntityHandles.Left(1), Options);
				break;
			case ESelectionType::Toggle:
				{
					FTypedElementIsSelectedOptions IsSelectedOptions;
					IsSelectedOptions.SetNameForTEDSIntegration(GetTEDSSelectionSetName());
					FTypedElementHandle* SelectHandle = EntityHandles.FindByPredicate([SelectionSet, &IsSelectedOptions](const FTypedElementHandle& Handle)
						{
							return Handle && !SelectionSet->IsElementSelected(Handle, IsSelectedOptions);
						});

					if (SelectHandle)
					{
						SelectionSet->SetSelection(MakeArrayView(SelectHandle, 1), Options);
					}
					else
					{
						SelectionSet->ClearSelection(Options);
					}
				}
				break;
			default:
				checkf(false, TEXT("Invalid input."));
				break;
			}
		}
	}
}

void FEntityPrefabToolkit::ClearSelection()
{
	// We are simply going to clear the TEv1 selection set, which should handle removing the selection column from TEDS
	UTypedElementSelectionSet* SelectionSet = GetEditorModeManager().GetEditorSelectionSet();
	SelectionSet->ClearSelection(FTypedElementSelectionOptions());

	bSelectionDirty = true;
}

TArray<TWeakObjectPtr<verse::entity>> FEntityPrefabToolkit::QuerySelectedEntities() const
{
	using namespace UE::Editor::DataStorage;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::QuerySelectedEntities");
	TArray<TWeakObjectPtr<verse::entity>> Selection;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS([&Selection](TNotNull<verse::entity*> Entity)
		{
			Selection.Add(Entity);
        	
		}, GetTEDSSelectionSetName());
	}
	else
	{
		if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			return Selection;
		}
		
		TArray<AEntityProxyActor*> SelectedEntities = EditorModeManager->GetEditorSelectionSet()->GetSelectedObjects<AEntityProxyActor>();

		for(AEntityProxyActor* ActorProxy : SelectedEntities)
		{
			Selection.Add(ActorProxy->GetEntity());
		}
	}
	
	return Selection;
}

TArray<TWeakObjectPtr<verse::component>> FEntityPrefabToolkit::QuerySelectedComponents() const
{
	using namespace UE::Editor::DataStorage;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::QuerySelectedComponents");
	TArray<TWeakObjectPtr<verse::component>> Selection;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedComponentInTEDS([&Selection](TNotNull<verse::component*> Component)
		{
			Selection.Add(Component);

		}, GetTEDSSelectionSetName());
	}

	return Selection;
}

#if WITH_AUTOMATION_WORKER
TArray<TWeakObjectPtr<verse::component>> FEntityPrefabToolkit::QueryComponentsOnSelectedEntity() const
{
	using namespace UE::Editor::DataStorage;

	TArray<TWeakObjectPtr<verse::component>> Result;

	if (!SubobjectEditor)
	{
		return Result;
	}

	const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!CoreProvider)
	{
		return Result;
	}

	TFunction<void(const FSubobjectEditorTreeNodePtrType&)> WalkNode = [&](const FSubobjectEditorTreeNodePtrType& Node)
	{
		for (const FSubobjectEditorTreeNodePtrType& Child : Node->GetChildren())
		{
			WalkNode(Child);
		}

		const FSubobjectData* NodeData = Node ? Node->GetDataSource() : nullptr;
		if (!NodeData)
		{
			return;
		}

		const auto* TedsRow = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
		if (!TedsRow || !UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(*CoreProvider, *TedsRow))
		{
			return;
		}

		for (RowHandle Row : UE::SceneGraphEditorUtil::GetRepresentedItems(*CoreProvider, *TedsRow))
		{
			const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
			if (UObjectColumn)
			{
				if (verse::component* Comp = Cast<verse::component>(UObjectColumn->Object.Get()))
				{
					Result.Add(Comp);
				}
			}
		}
	};

	for (const FSubobjectEditorTreeNodePtrType& Root : SubobjectEditor->GetRootNodes())
	{
		WalkNode(Root);
	}

	return Result;
}
#endif // WITH_AUTOMATION_WORKER

TArray<UE::Editor::DataStorage::RowHandle> FEntityPrefabToolkit::QuerySelectedRemovedComponents() const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Rows;
	if (!HierarchyViewer || !DataStorage)
	{
		return Rows;
	}

	HierarchyViewer->ForEachSelectedRow([this, &Rows](RowHandle Row)
	{
		if (DataStorage->HasColumns<FPrefabRemovedComponentColumn>(Row))
		{
			Rows.Add(Row);
		}
	});

	return Rows;
}

TArray<UE::Editor::DataStorage::RowHandle> FEntityPrefabToolkit::QuerySelectedRemovedEntities() const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Rows;
	if (!HierarchyViewer || !DataStorage)
	{
		return Rows;
	}

	HierarchyViewer->ForEachSelectedRow([this, &Rows](RowHandle Row)
	{
		if (DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row))
		{
			Rows.Add(Row);
		}
	});

	return Rows;
}

void FEntityPrefabToolkit::SelectDescendants(bool bImmediateChildrenOnly, bool bAppendSelection, bool bSelectComponents)
{
	using namespace UE::Editor::DataStorage;
	
	if (AreEditorDataStorageFeaturesEnabled() && DataStorage && HierarchyViewer)
	{
		const FHierarchyHandle Hierarchy = DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (DataStorage->IsValidHierarchyHandle(Hierarchy))
		{
			TArray<FTypedElementHandle> Handles;
			auto GetHandleForRow = [this, &Handles, bSelectComponents](const ICoreProvider& Storage, RowHandle Row)
			{
				if (UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
					*DataStorage, PrefabEditorScopeRow, Row, UE::EntityEditor::AccessSpecifier::EVisibleAs::OwnClass).bAllowed)
				{
					if (Storage.IsDerivedFromTable(Row, ALevelEntity::GetEntityDataStorageTableName()) ||
						(bSelectComponents && Storage.IsDerivedFromTable(Row, "EntityComponentTable")))
					{
						if (const FTedsTypedElementColumn* HandleColumn = Storage.GetColumn<FTedsTypedElementColumn>(Row))
						{
							Handles.Add(HandleColumn->Handle);
						}
					}
				}
			};
			HierarchyViewer->ForEachSelectedRow([this, bImmediateChildrenOnly, Hierarchy, &GetHandleForRow, bAppendSelection](RowHandle Row)
			{
				if (DataStorage->IsRowAvailable(Row))
				{
					if (bImmediateChildrenOnly)
					{
						DataStorage->IterateChildren(Hierarchy, Row, [&GetHandleForRow]
							(const ICoreProvider& Storage, RowHandle Child)
						{
							GetHandleForRow(Storage, Child);
							return true;
						});
					}
					else
					{
						DataStorage->WalkDepthFirst(Hierarchy, Row, [Row, &GetHandleForRow, bAppendSelection]
							(const ICoreProvider& Storage, RowHandle, RowHandle Target)
						{
							if (Target != Row)
							{
								GetHandleForRow(Storage, Target);
							}
						});
					}
				}
			});
			if (!Handles.IsEmpty())
			{
				SelectEntities(Handles, bAppendSelection ? ESelectionType::Append : ESelectionType::Replace);
			}
		}
	}
}

TArray<UEntityPrefab*> FEntityPrefabToolkit::QuerySelectedPrefabAssets() const
{
	TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	TArray<UEntityPrefab*> SelectedPrefabAssets;

	for (const TWeakObjectPtr<verse::entity>& EntityPtr : SelectedEntities)
	{
		const verse::entity* Entity = EntityPtr.Get();
		if (!Entity)
		{
			continue;
		}

		if (UE::SceneGraphUtil::IsPrefabInstanceRoot(Entity) || UE::SceneGraphUtil::IsPrefabInstanceRootNested(Entity))
		{
			if (UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(Entity, /*bSearchNested=*/ true))
			{
				SelectedPrefabAssets.AddUnique(Prefab);
			}
		}
	}

	return SelectedPrefabAssets;
}

bool FEntityPrefabToolkit::IsComponentSelectionValid() const
{
	return bComponentSelectionValid;
}

void FEntityPrefabToolkit::SelectComponentInSubobjectEditor(const verse::component* Component, bool bSelectUsingCtrlDown)
{
	auto SearchEditorTree = [](auto&& Self, const FSubobjectEditorTreeNodePtrType& Node, TFunctionRef<void(FSubobjectEditorTreeNodePtrType Ptr)> Ftor) -> void
	{
		for (const FSubobjectEditorTreeNodePtrType& Child : Node->GetChildren())
		{
			Self(Self, Child, Ftor);
		}
		Ftor(Node);
	};

	auto GetComponentDataStorageRowHandles = [this](UE::Editor::DataStorage::RowHandle RowHandle, const verse::component* InComponent) -> TArray<UE::Editor::DataStorage::RowHandle>
	{
		TArray<UE::Editor::DataStorage::RowHandle> FoundRows;

		if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = DataStorage->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(RowHandle))
		{
			for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
			{
				const FTypedElementUObjectColumn* UObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row);

				if (UObjectColumn && DataStorage->HasColumns<FEntityComponentTag>(Row))
				{
					if (InComponent == Cast<verse::component>(UObjectColumn->Object.Get()))
					{
						FoundRows.Add(Row);
					}
				}
			}
		}

		return FoundRows;
	};

	const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();

	for (const FSubobjectEditorTreeNodePtrType& Root : RootNodes)
	{
		if (const FSubobjectDataSubsystemContextData_TedsRow* const RootRow = Root->GetDataHandle().GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
		{
			// Search through the TreeNodes and look through FSubobjectDataSubsystemRowReferenceCollection for each visited node to find Component
			FSubobjectEditorTreeNodePtrType FoundTreeNode = nullptr;
			SearchEditorTree(SearchEditorTree, Root, [Component, GetComponentDataStorageRowHandles, &FoundTreeNode](FSubobjectEditorTreeNodePtrType TreeNode) -> void
			{
				const FSubobjectDataHandle DataHandle = TreeNode->GetDataHandle();
				if (const FSubobjectDataSubsystemContextData_TedsRow* const TRow = DataHandle.GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
				{
					const UE::Editor::DataStorage::RowHandle ComponentRowHandle = TRow->GetRow();
					const TArray<UE::Editor::DataStorage::RowHandle> FoundRows = GetComponentDataStorageRowHandles(ComponentRowHandle, Component);
					if (FoundRows.Num())
					{
						FoundTreeNode = TreeNode;
						return;
					}
				}
			});

			if (FoundTreeNode)
			{
				if (!SubobjectEditor->GetSelectedNodes().Contains(FoundTreeNode))
				{
					SubobjectEditor->SelectNode(FoundTreeNode, bSelectUsingCtrlDown);
				}
				return;
			}
		}
	}
}

void FEntityPrefabToolkit::SelectComponentsInSubobjectEditor(TConstArrayView<TWeakObjectPtr<verse::component>> Components)
{
	SubobjectEditor->ClearSelection();

	const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();

	// Incompatible when the selected components belong to a different entity type than what the outliner resolved (No root node found for the selected components)
	bComponentSelectionValid = !(RootNodes.IsEmpty() && Components.Num() > 0);

	for (const TWeakObjectPtr<verse::component>& ComponentWeak : Components)
	{
		if (const verse::component* Component = ComponentWeak.Get())
		{
			SelectComponentInSubobjectEditor(Component, /*bSelectUsingCtrlDown*/ true);
		}
	}
}

void FEntityPrefabToolkit::OnHierarchyViewerSelectionChanged(UE::Editor::DataStorage::RowHandle, ESelectInfo::Type SelectInfo)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	if (!bSelectionDirty)
	{
		// Handle selection for ghost rows (FPrefabRemovedEntityTag / FPrefabRemovedComponentColumn). These don't back a UObject and
		// shouldn't drive typed-element selection. Leave the selection iff only ghost rows are selected so right-click context menus
		// stay valid for ghost rows.
		bool bAnyLiveRow = false;
		bool bAnyGhostRow = false;
		HierarchyViewer->ForEachSelectedRow([this, &bAnyLiveRow, &bAnyGhostRow](UE::Editor::DataStorage::RowHandle Row)
		{
			// Once any live row is found, the outer "ghost-only selection" check is false
			if (bAnyLiveRow)
			{
				return;
			}

			if (DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				bAnyLiveRow = true;
			}
			else if (DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row) || DataStorage->HasColumns<FPrefabRemovedComponentColumn>(Row))
			{
				bAnyGhostRow = true;
			}
		});

		if (bAnyGhostRow && !bAnyLiveRow)
		{
			return;
		}

		ClearSelection();

		HierarchyViewer->ForEachSelectedRow([this](UE::Editor::DataStorage::RowHandle Row)
		{
			if (FTypedElementUObjectColumn* Object = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				if (verse::entity* Entity = Cast<verse::entity>(Object->Object.Get()))
				{
					SelectEntity(Entity, ESelectionType::Append);
				}
				else if (verse::component* Component = Cast<verse::component>(Object->Object.Get()))
				{
					// Add components to TypedElementSelectionSet
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Component, /*bAllowCreate =*/ true);
					SelectEntities(Handle.IsSet() ? MakeArrayView(&Handle, 1) : TArrayView<FTypedElementHandle>(), ESelectionType::Append);
				}
			}
		});
	}
}

void FEntityPrefabToolkit::OnEditorModeManagerSelectionChanged(const UTypedElementSelectionSet* InSelectionSet)
{
	bSelectionDirty = true;
}

void FEntityPrefabToolkit::PreEditorModeManagerSelectionChanged(const UTypedElementSelectionSet* InSelectionSet)
{
	if (DetailsView)
	{
		// See comment inside the OnRemove<FTypedElementSelectionColumn> query
		DetailsView->SetObjects(TArray<UObject*>({}));
	}
}

UObject* FEntityPrefabToolkit::GetSubobjectEditorContextObject() const
{
	using namespace EntityPrefabToolkitLocals;

	TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	if (HaveSingleElementSelection(SelectedEntities))
	{
		return SelectedEntities[0].Get();
	}

	TArray<TWeakObjectPtr<verse::component>> SelectedComponents = QuerySelectedComponents();
	verse::entity* CommonEntityParent = nullptr;
	if (ComponentsHaveCommonEntity(SelectedComponents, CommonEntityParent))
	{
		return CommonEntityParent;
	}

	// Multi selection is not supported, just show an empty details panel
	return nullptr;
}

void FEntityPrefabToolkit::OnSubobjectEditorSelectionChanged(const TArray<TSharedPtr<FSubobjectEditorTreeNode, ESPMode::ThreadSafe>>& SelectedNodes)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	TArray<UObject*> SelectedObjects;
	using namespace UE::Editor::DataStorage;
	const ICoreProvider* CoreProvider = nullptr;
	for (FSubobjectEditorTreeNodePtrType NodePtr : SelectedNodes)
	{
		const FSubobjectData* NodeData = NodePtr ? NodePtr->GetDataSource() : nullptr;
		if (NodeData)
		{
			auto AsTedsRow = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			auto AsSingleUObject = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_SingleUObjectContextObject>();
			if (AsTedsRow)
			{
				if (!CoreProvider)
				{
					CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
					check(CoreProvider);
				}
				
				if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(AsTedsRow->GetRow()))
				{
					for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
					{
						const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
						if (UObjectColumn && (CoreProvider->HasColumns<FEntityTag>(Row) || CoreProvider->HasColumns<FEntityComponentTag>(Row)))
						{
							SelectedObjects.Add(UObjectColumn->Object.Get());
						}
					}
				}
			}
			else if (AsSingleUObject)
			{
				SelectedObjects.Add(const_cast<UObject*>(NodeData->GetObject<UObject>()));
			}
		}
	}
	DetailsView->SetObjects(SelectedObjects);
}

bool FEntityPrefabToolkit::SelectionContainsRootEntity() const
{
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();

	for(TWeakObjectPtr<verse::entity> Entity : SelectedEntities)
	{
		if(Entity.IsValid() && IsRootEntity(Entity.Get()))
		{
			return true;
		}
	}

	return false;
}

void FEntityPrefabToolkit::UpdateGizmoPivotLocation(TConstArrayView<TWeakObjectPtr<verse::entity>> EntitySelection, TConstArrayView<TWeakObjectPtr<verse::component>> ComponentSelection)
{
	FVector PivotLocationToUpdate = FVector::ZeroVector;
	bool bHasTransformComponent = false;
	int32 NumTransforms = 0;
	for (TWeakObjectPtr<const verse::entity> SelectedEntityWeak : EntitySelection)
	{
		if (!SelectedEntityWeak.IsValid())
		{
			continue;
		}
		if (const verse::transform_component* TransComp = SelectedEntityWeak->GetComponentByType<verse::transform_component>())
		{
			PivotLocationToUpdate += TransComp->GetGlobalFTransform().GetTranslation();
			bHasTransformComponent = true;
			++NumTransforms;
		}
	}

	if (IsComponentSelectionValid())
	{
		for (TWeakObjectPtr<const verse::component> SelectedComponentWeak : ComponentSelection)
		{
			if (const verse::transform_component* const TransComp = Cast<const verse::transform_component>(SelectedComponentWeak.Get()))
			{
				PivotLocationToUpdate += TransComp->GetGlobalFTransform().GetTranslation();
				bHasTransformComponent = true;
				++NumTransforms;
			}
		}
	}

	PivotLocationToUpdate /= FMath::Max(NumTransforms, 1);

	// Update the gizmo and mode manager
	GetEditorModeManager().SetPivotLocation(PivotLocationToUpdate, false);
	GetEditorModeManager().SetSelectionHasSceneComponent(bHasTransformComponent);
}
