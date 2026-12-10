// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabToolkit.h"

#include "Algo/AllOf.h"
#include "Algo/RemoveIf.h"
#include "Containers/VersePath.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "EditorModeManager.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Engine/Blueprint.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "HAL/PlatformApplicationMisc.h"
#include "LevelEntity.h"
#include "Modules/ModuleManager.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "ToolMenus.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"

#define LOCTEXT_NAMESPACE "EntityPrefabToolkit"

namespace EntityPrefabToolkitLocals
{
	// Adds the entities to delete, and their parents to reselect afterwards.
	void GatherEntitiesToDelete(TConstArrayView<TWeakObjectPtr<verse::entity>> Entities, TArray<FTypedElementHandle>& OutElements, TArray<TWeakObjectPtr<verse::entity>>& OutReselectAnchors)
	{
		for (const TWeakObjectPtr<verse::entity>& EntityPtr : Entities)
		{
			const verse::entity* Entity = EntityPtr.Get();
			if (!Entity)
			{
				continue;
			}

			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate=*/ false);
			if (Handle.IsSet())
			{
				OutElements.Add(Handle);
				OutReselectAnchors.AddUnique(Entity->GetParentNative());
			}
		}
	}

	// Adds the components to delete, and their owner entities to reselect afterwards.
	void GatherComponentsToDelete(TConstArrayView<TWeakObjectPtr<verse::component>> Components, TArray<FTypedElementHandle>& OutElements, TArray<TWeakObjectPtr<verse::entity>>& OutReselectAnchors)
	{
		for (const TWeakObjectPtr<verse::component>& ComponentPtr : Components)
		{
			verse::component* Component = ComponentPtr.Get();
			verse::entity* Entity = Component ? Component->GetEntity() : nullptr;
			if (!Entity)
			{
				continue;
			}

			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Component, /*bAllowCreate=*/ false);
			if (Handle.IsSet())
			{
				OutElements.Add(Handle);
				OutReselectAnchors.AddUnique(Entity);
			}
		}
	}
}

bool FEntityPrefabToolkit::CanDeleteSelection() const
{
	if (!IsEditingEnabled())
	{
		return false;
	}

	const bool bHasComponents = !QuerySelectedComponents().IsEmpty();

	// Removed-component and removed-entity rows can't be deleted, so a mixed selection with them is ambiguous.
	if (bHasComponents && (!QuerySelectedRemovedComponents().IsEmpty() || !QuerySelectedRemovedEntities().IsEmpty()))
	{
		return false;
	}

	return (bHasComponents || !QuerySelectedEntities().IsEmpty()) && !SelectionContainsRootEntity();
}

void FEntityPrefabToolkit::DeleteSelection()
{
	using namespace EntityPrefabToolkitLocals;

	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	UTypedElementCommonActions* CommonActions = ToolkitHost.IsValid() ? ToolkitHost.Pin()->GetCommonActions() : nullptr;
	UWorld* World = GetWorld();
	if (!SelectionSet || !CommonActions || !World)
	{
		return;
	}

	TArray<FTypedElementHandle> ElementsToDelete;
	TArray<TWeakObjectPtr<verse::entity>> ReselectAnchors;
	// Children and components of deleted entities go with them; the world interfaces skip anything already destroyed, and destroyed
	// anchors drop out of the reselection because they are marked as garbage.
	GatherEntitiesToDelete(QuerySelectedEntities(), ElementsToDelete, ReselectAnchors);
	GatherComponentsToDelete(QuerySelectedComponents(), ElementsToDelete, ReselectAnchors);

	if (ElementsToDelete.IsEmpty())
	{
		return;
	}

	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	FScopedTransaction Transaction(LOCTEXT("DeleteSelection", "Delete Selection"));
	if (!CommonActions->DeleteNormalizedElements(UTypedElementRegistry::GetInstance()->CreateElementList(ElementsToDelete), World, SelectionSet, FTypedElementDeletionOptions()))
	{
		// Nothing was deleted, so keep the current selection.
		Transaction.Cancel();
		return;
	}

	TArray<FTypedElementHandle> AnchorHandles;
	for (const TWeakObjectPtr<verse::entity>& AnchorPtr : ReselectAnchors)
	{
		const verse::entity* Anchor = AnchorPtr.Get();
		const FTypedElementHandle Handle = Anchor ? UE::EntityTypedElementSupport::AcquireTypedElementHandle(Anchor, /*bAllowCreate=*/ true) : FTypedElementHandle();
		if (Handle.IsSet())
		{
			AnchorHandles.Add(Handle);
		}
	}

	SelectEntities(AnchorHandles, ESelectionType::Replace);
}

bool FEntityPrefabToolkit::CanCopySelectedEntities() const
{
	// Components don't support copy or duplicate currently
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	if (SelectedEntities.IsEmpty() || !QuerySelectedComponents().IsEmpty())
	{
		return false;
	}

	for (TWeakObjectPtr<verse::entity> EntityPtr : SelectedEntities)
	{
		verse::entity* Entity = EntityPtr.Get();
		if (!IsValid(Entity) || !UE::SceneGraphUtil::CanExportEntity(Entity) || IsRootEntity(Entity))
		{
			return false;
		}
	}

	return true;
}

void FEntityPrefabToolkit::CopySelectedEntities()
{
	auto PinnedToolkitHost = ToolkitHost.Pin();
	if (!PinnedToolkitHost)
	{
		return;
	}

	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	UTypedElementCommonActions* CommonActions = ToolkitHost.Pin()->GetCommonActions();
	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		// Disable the function if any of these are AEntityProxyActor
		bool bHasActorProxy = false;
		SelectionSet->ForEachSelectedElementHandle([&bHasActorProxy](const FTypedElementHandle& Handle)
			{
				if (Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(Handle, /*bSilent*/ true)))
				{
					bHasActorProxy = true;
					return false;
				}
				return true;
			});
		if (bHasActorProxy)
		{
			return;
		}
	}
	else
	{
		SelectionSet->ForEachSelectedElementHandle([](const FTypedElementHandle& Handle)
			{
				if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(Handle, true)))
				{
					Proxy->PrepareEntityDuplication();
				}
			
				return true;
			});
	}
	CommonActions->CopySelectedElements(SelectionSet);
}

bool FEntityPrefabToolkit::CanCutSelectedEntities() const
{
	return CanCopySelectedEntities() && CanDeleteSelection();
}

void FEntityPrefabToolkit::CutSelectedEntities()
{
	CopySelectedEntities();
	DeleteSelection();
}

bool FEntityPrefabToolkit::CanPasteCopiedEntities()
{
	// We are simply mirroring what UEditorEngine::CanPasteSelectedActorsFromClipboard does to check if paste is valid, but we could probably use a more
	// robust system in the future once we handle copying entities directly
	FString PasteString;
	FPlatformApplicationMisc::ClipboardPaste(PasteString);
	return IsEditingEnabled() && PasteString.StartsWith( "Begin ElementGroup" );
}

void FEntityPrefabToolkit::PasteSelectedEntities()
{
	const FScopedTransaction Transaction(LOCTEXT("PasteEntities", "Paste Entities"));
	
	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	
	TArray<FTypedElementHandle> PastedHandles;
	TSharedPtr<IToolkitHost> PinnedToolkitHost = ToolkitHost.Pin();
	if (!PinnedToolkitHost)
	{
		return;
	}

	UTypedElementCommonActions* CommonActions = PinnedToolkitHost->GetCommonActions();
	FTypedElementPasteOptions Options;
	
	Options.PasteUnder = UE::EntityTypedElementSupport::AcquireTypedElementHandle(RootEntity.Get(), true);
	PastedHandles = CommonActions->PasteElements(SelectionSet, AdvancedPreviewScene->GetWorld(), Options);
	
	// Paste is enabled for any element group on the clipboard, including ones this editor can't paste (such as components),
	// so nothing may have been pasted. Leave the selection alone then: changing it would record into the transaction and
	// make it discard the redo history.
	if (PastedHandles.IsEmpty())
	{
		return;
	}

	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
		for (const FTypedElementHandle& ElementHandle : PastedHandles)
		{
			TTypedElement<ITypedElementObjectInterface> ObjectInterface = Registry->GetElement<ITypedElementObjectInterface>(ElementHandle);
			if (ObjectInterface)
			{
				/*
				 * We need to call PostDuplicate on proxy actors so the actual underlying entity is properly duplicated after the paste
				 * Note: We cast to AEntityProxyActor but store as AActor on purpose, because we want to make sure this is only run on entities,
				 * but AEntityProxyActor::PostDuplicate is protected, so we call the Actor version
				 */
				if (AActor* PastedActor = ObjectInterface.GetObjectAs<AEntityProxyActor>())
				{
					PastedActor->PostDuplicate(EDuplicateMode::Normal);
				}
			}
		}
	}
	
	SelectionSet->SetSelection(PastedHandles, FTypedElementSelectionOptions().SetNameForTEDSIntegration(SelectionSetName));
}

void FEntityPrefabToolkit::DuplicateSelectedEntities()
{
	const FScopedTransaction Transaction(LOCTEXT("DuplicateEntities", "Duplicate Entities"));

	TArray<TWeakObjectPtr<verse::entity>> EntitiesToDuplicate = QuerySelectedEntities();
	TArray<FTypedElementHandle> DuplicatedElementHandles;

	TMap<const verse::entity*, TMap<FString, TSet<int32>>> LocalDuplicateSuffixesMap;

	for (TWeakObjectPtr<verse::entity>& EntityWeak : EntitiesToDuplicate)
	{
		if(EntityWeak.Get())
		{
			FName DuplicateNameOverride = UE::EntityNameHelpers::GetEntityNameWithoutGuid(EntityWeak.Get()->GetFName());
			DuplicateNameOverride = UE::EntityNameHelpers::MakeIncrementedEntityName(EntityWeak.Get()->GetParentNative(), DuplicateNameOverride.ToString(), &LocalDuplicateSuffixesMap);

			if (verse::entity* Entity = UE::SceneGraphUtil::DuplicateEntity(EntityWeak.Get(), DuplicateNameOverride))
			{
				DuplicatedElementHandles.Add(UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true));
			}
		}
	}

	// Select the newly duplicated entities
	GetEditorModeManager().GetEditorSelectionSet()->SetSelection(
		DuplicatedElementHandles, 
		FTypedElementSelectionOptions().SetNameForTEDSIntegration(GetTEDSSelectionSetName()));
}

bool FEntityPrefabToolkit::CanRenameSelectedEntities() const
{
	// Cannot rename the root entity as it just reverts on saving anyways.
	// We can also only rename if a single item is selected and the entity does not belong to a nested prefab.
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	return IsEditingEnabled()
		&& SelectedEntities.Num() == 1 && SelectedEntities[0].IsValid()
		&& !SelectionContainsRootEntity()
		&& UE::SceneGraphUtil::CanRenameEntity(SelectedEntities[0].Get());
}

void FEntityPrefabToolkit::RenameSelectedEntities()
{
	using namespace UE::Editor::DataStorage;
	
	// The selection is already synced to our selection so we simply execute a rename there
	if (FTableViewerRenameSelectionColumn* RenameEventColumn
		= DataStorage->GetColumn<FTableViewerRenameSelectionColumn>(HierarchyViewer->GetWidgetRowHandle()))
	{
		if (RenameEventColumn->OnRenameSelection)
		{
			RenameEventColumn->OnRenameSelection->Broadcast();
		}
	}
}

bool FEntityPrefabToolkit::CanDuplicateSelectedEntities() const
{
	return IsEditingEnabled() && CanCopySelectedEntities()
		&& Algo::AllOf(QuerySelectedEntities(), [](const TWeakObjectPtr<verse::entity>& EntityPtr)
		{
			const verse::entity* Entity = EntityPtr.Get();
			return IsValid(Entity) && UE::SceneGraphUtil::CanDuplicateEntity(Entity);
		});
}

#undef LOCTEXT_NAMESPACE
