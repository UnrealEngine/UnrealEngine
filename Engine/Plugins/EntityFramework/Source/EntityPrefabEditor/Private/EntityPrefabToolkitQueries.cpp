// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabToolkit.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "Columns/EntityIdentificationColumns.h" // FEntityTag
#include "Columns/VerseAccessSpecifierColumns.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Entity.h"
#include "Modules/ModuleManager.h"
#include "PrefabEditorViewportPrivateColumns.h"
#include "PrefabEditorViewportPurpose.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsEditorCompatibility/Public/Factories/TedsEditorHierarchyFactory.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "TedsTypeInfoUtils.h"
#include "ToolMenus.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"

void FEntityPrefabToolkit::SetupQueries()
{
	using namespace UE::Editor::DataStorage::Queries;
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	
	if(DataStorage && Compatibility)
	{
		// Rebuild the subobject editor tree when selected object requires a sync to world
		// Avoids missed updates when components added
		QueryHandles.Add(DataStorage->RegisterQuery(
		Select(
			TEXT("On Prefab Editor Sync Needed"),
			FObserver::OnAdd<FTypedElementSyncBackToWorldTag>(),
			[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
				{
					bNeedsRefresh = true;
				}
			})
			.Where()
				.All<FEntityTag>()
		 .Compile()));
		
		// Register a query to select an item when the selection column is added to it
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("On Prefab Editor Selection Changed"),
				FObserver::OnAdd<FTypedElementSelectionColumn>(),
				[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
					{
						bSelectionDirty = true;
					}
				})
				.Where()
					.Any<FEntityTag, FEntityComponentTag>()
 			.Compile()));

		/* Register a query to select nothing if the currently selected item was deleted
		 * This is fired even when we call ClearSelection() to select an entity, but that is fine because the OnAdd observer
		 * is called after this since we first clear the selection, and then add the selection column to the newly selected item
		 */
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("On Prefab Editor Selection Removed"),
				FObserver::OnRemove<FTypedElementSelectionColumn>(),
				[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn)
				{
					if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
					{
						if (DetailsView)
						{
							// Because our update from selection is deferred, the detail panel update is deferred. However, a
							//  detail panel refresh might be requested and processed before we have a chance to update the
							//  viewed object. In case of undoing a duplication, this results in looking at an invalid entity.
							// So, go ahead and immediately clear the detail panel now, rather than waiting until tick.
							DetailsView->SetObjects(TArray<UObject*>({}));
						}
						bSelectionDirty = true;
					}
				})
			.Compile()));

		// Invalidate the viewport on entity or component addition/removal
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update viewport on Entity add"),
				FObserver::OnAdd<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& , RowHandle , const FTypedElementWorldColumn& WorldColumn )
				{
					if (WorldColumn.World.Get() == AdvancedPreviewScene->GetWorld())
					{
						bNeedsRefresh = true;
					}
				})
			.Where()
				.Any<FEntityTag, FEntityComponentTag>()
			.Compile()));
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update viewport on Entity remove"),
				FObserver::OnRemove<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle, const FTypedElementWorldColumn& WorldColumn)
				{
					if (WorldColumn.World.Get() == AdvancedPreviewScene->GetWorld())
					{
						bNeedsRefresh = true;
					}
				})
			.Where()
				.Any<FEntityTag, FEntityComponentTag>()
			.Compile()));

		// Archetype components on prefab entities never get FTypedElementWorldColumn (they have no live world),
		// so the world-column observers above never fire for them.  Watch FEntityComponentTag directly so that
		// adding or removing a component on an archetype always triggers a tree rebuild.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update subobject tree on archetype component add"),
				FObserver::OnAdd<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bNeedsRefresh = true;
				})
			.Compile()));

		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update subobject tree on archetype component remove"),
				FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bNeedsRefresh = true;
				})
			.Compile()));
		
		// When a selected component row is deleted (this may happen outside the outliner via Subobjecteditor), fall back to selecting its 
		// owning entity instead of having nothing selected
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Select parent entity when selected component is deleted"),
				FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& Context, RowHandle ComponentRow, const FTypedElementSelectionColumn& SelectionColumn)
					{
						if (GetTEDSSelectionSetName() != SelectionColumn.SelectionSet)
						{
							return;
						}

						RowHandle EntityRow = Context.GetParentRow(ComponentRow);
						if (!Context.IsRowAssigned(EntityRow))
						{
							return;
						}

						Context.PushCommand([this, EntityRow]()
							{
								if (Compatibility::FTypedElementColumn* TypedElementCol =
									DataStorage->GetColumn<Compatibility::FTypedElementColumn>(EntityRow))
								{
									if (TypedElementCol->Handle)
									{
										// Select the parent row
										SelectEntities(MakeArrayView(&TypedElementCol->Handle, 1), ESelectionType::Replace);
									}
								}
							});
					})
			.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
			.Compile()));

		// Runs after Verse recompile rebuilds the class hierarchy: recompiling clears and re-adds the class type info
		// rows, and running any earlier would see the hierarchy not yet built (e.g. a component with no children yet).
		// Rebuilds the component filter list, and flags Verse access for a refresh since the lookup needs the class hierarchy to resolve
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update component filters and Verse access on Built Class Hierarchy"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage->GetQueryTickGroupName(EQueryTickGroups::Default))
					.MakeActivatable(UE::Editor::DataStorage::TypeInfo::PostClassSetupActionName),
				[this](IQueryContext& Context, const RowHandle*, const FTypedElementClassTypeInfoColumn* ClassTypeColumns)
				{
					bVerseAccessNeedsRefresh.store(true, std::memory_order_relaxed);
					if (!bRebuildFilters.load(std::memory_order_relaxed))
					{
						const UClass* ComponentClass = verse::component::StaticClass();
						for (const FTypedElementClassTypeInfoColumn& ClassTypeColumn :
							MakeArrayView(ClassTypeColumns, static_cast<int32>(Context.GetRowCount())))
						{
							const UClass* ClassTypeInfo = ClassTypeColumn.TypeInfo.Get();
							if (ClassTypeInfo && ClassTypeInfo->IsChildOf(ComponentClass))
							{
								bRebuildFilters.store(true, std::memory_order_relaxed);
								break;
							}
						}
					}
				})
			.Where()
				.Any<FVerseTypeInfoTag>()
			.Compile()));

		// Editing a field's access level changes what the preview can see. Matches only prefab editor scope rows.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Refresh Prefab Editor Verse access on field access change"),
				FProcessor(EQueryTickPhase::FrameEnd, DataStorage->GetQueryTickGroupName(EQueryTickGroups::Default))
					.MakeActivatable(UE::EntityEditor::VerseFields::FieldAccessChangedActivationName),
				[this](IQueryContext& Context, RowHandle Row, const FPrefabEditorWidgetsPurposeScopeInfo&)
				{
					if (Row == PrefabEditorScopeRow)
					{
						bVerseAccessNeedsRefresh = true;
					}
				})
			.Compile()));

		// Rebuilding this prefab's class replaces the root entity's row. Store the new one so the scope's root row doesn't point at the old one.
		// TODO: Remove this if reinstancing stops destroying TEDS rows.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update editing scope root row on root entity add"),
				FObserver::OnAdd<FPrefabColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& Context, RowHandle Row, const FPrefabColumn&, const FTypedElementUObjectColumn& ObjectColumn)
				{
					const UClass* PrefabGeneratedClass = GetPrefabGeneratedClass();
					if (PrefabGeneratedClass == nullptr || ObjectColumn.Object.Get() != PrefabGeneratedClass->GetDefaultObject(/*bCreateIfNeeded=*/ false))
					{
						return;
					}

					Context.PushCommand([this, Row]()
					{
						SetEditingScopeRootRow(Row);
					});
				})
			.Where()
				.All<FEntityTag, FTypedElementClassDefaultObjectTag>()
			.Compile()));

		// Keep the access preview marks on the outliner's cells up to date
		const UScriptStruct* CellWidgetTag = HierarchyViewer ? HierarchyViewer->GetCellWidgetTag() : nullptr;
		if (CellWidgetTag && DataStorage->IsRowAvailable(PrefabEditorScopeRow))
		{
			// A cell's mark depends on other rows (its scope, ancestors and fields), so it's updated in a command after the query
			auto QueueAccessPreviewMarkUpdate = [Storage = DataStorage]
				(IQueryContext& Context, FTedsRowHandle CellWidgetRow, FTedsRowHandle DataRow) -> void
			{
				Context.PushCommand([Storage, CellWidgetRow, DataRow]() -> void
				{
					using namespace UE::EntityEditor::AccessSpecifier;

					if (Storage->IsRowAvailable(CellWidgetRow))
					{
						UpdateCellAccessPreviewMark(*Storage, CellWidgetRow, DataRow);
					}
				});
			};

			// Cells coming into view are marked once they're tagged, so they're drawn unmarked until the command runs
			QueryHandles.Add(DataStorage->RegisterQuery(
				Select(
					TEXT("Mark new Prefab Editor outliner cells"),
					FObserver(FObserver::EEvent::Add, CellWidgetTag).SetExecutionMode(EExecutionMode::GameThread),
					[this, QueueAccessPreviewMarkUpdate](IQueryContext& Context, RowHandle CellWidgetRow, const FTypedElementRowReferenceColumn& RowReference)
					{
						// Only the Mark visualization marks cells
						if (LastAccessPreview.IsPreviewActive() && LastAccessPreview.Visualization == EVerseAccessPreviewVisualization::Mark)
						{
							QueueAccessPreviewMarkUpdate(Context, CellWidgetRow, RowReference.Row);
						}
					})
				.Compile()));

			// The scope row is unique per editor, so it keeps the activation name unique when prefabs share an identifier
			MarkOutlinerForAccessPreviewActivationName = FName(*FString::Printf(TEXT("EntityPrefabEditor.MarkOutlinerForAccessPreview.%llu"),
				PrefabEditorScopeRow.AsNumber()));

			QueryHandles.Add(DataStorage->RegisterQuery(
				Select(
					TEXT("Update access preview marks on Prefab Editor outliner cells"),
					FProcessor(EQueryTickPhase::FrameEnd, DataStorage->GetQueryTickGroupName(EQueryTickGroups::SyncWidgets))
						.SetExecutionMode(EExecutionMode::GameThread)
						.MakeActivatable(MarkOutlinerForAccessPreviewActivationName),
					[QueueAccessPreviewMarkUpdate](IQueryContext& Context, RowHandle CellWidgetRow, const FTypedElementRowReferenceColumn& RowReference)
					{
						QueueAccessPreviewMarkUpdate(Context, CellWidgetRow, RowReference.Row);
					})
				.Where()
					.All(CellWidgetTag)
				.Compile()));
		}
	}
	else
	{
		// If we can't register observers to update our viewports, use the world callbacks for the proxy actors
		OnActorSpawnedHandle = AdvancedPreviewScene->GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateSPLambda(this, [this](AActor*) { InvalidateViewport(); }));
		OnActorDestroyedHandle = AdvancedPreviewScene->GetWorld()->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateSPLambda(this, [this](AActor*) { InvalidateViewport(); }));
	}
}

void FEntityPrefabToolkit::ShutdownQueries()
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		// We probably didn't have TEDS enabled.
		ensure(QueryHandles.IsEmpty());
		return;
	}

	for (QueryHandle Handle : QueryHandles)
	{
		DataStorage->UnregisterQuery(Handle);
	}
	DataStorage->UnregisterQuery(PrefabColumnQueryHandle);
	DataStorage->UnregisterQuery(AlertColumnsQueryHandle);
	QueryHandles.Reset();
}
