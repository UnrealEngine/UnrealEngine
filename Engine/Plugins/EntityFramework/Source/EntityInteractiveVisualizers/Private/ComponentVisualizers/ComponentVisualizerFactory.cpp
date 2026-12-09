// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/ComponentVisualizerFactory.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Component.h"
#include "ComponentVisualizerProviderRegistry.h"
#include "ComponentVisualizers/DefaultComponentIcon.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Engine/World.h"
#include "Entity.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "HAL/IConsoleManager.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphUtil.h"
#include "TransformEntityComponent.h"
#include "VisualizerColumns.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ComponentVisualizerFactory)

namespace UE::InteractiveVisualizers::Entity
{

namespace ComponentVisualizerFactoryLocals
{
	using namespace UE::Editor::DataStorage;

	// Marks every component row implied by the (de)selected object dirty for the reconcile processor. Both the
	// add and remove selection observers funnel through here; neither touches the visualizer column directly.
	void MarkImpliedComponentsDirty(IQueryContext& Context, UObject* SelectedObject)
	{
		const ICompatibilityProvider* const Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		if (Compatibility == nullptr)
		{
			return;
		}

		TArray<verse::component*> Components;
		FComponentVisualizerProviderRegistry::Get().GatherImpliedComponents(SelectedObject, Components);

		// The default icon sits on a transform component, which no provider gathers.
		if (verse::transform_component* const SelectedTransform = Cast<verse::transform_component>(SelectedObject))
		{
			Components.Add(SelectedTransform);
		}
		else if (verse::entity* const SelectedEntity = Cast<verse::entity>(SelectedObject))
		{
			UE::SceneGraphUtil::ForEachComponentInSubtreeOfType<verse::transform_component>(SelectedEntity,
				[&Components](TNotNull<verse::transform_component*> Transform)
				{
					Components.Add(Transform);
					return true;
				});

			// An entity without a transform component shows through the icon of the one it uses.
			const verse::transform_component* const UsedTransform = UE::SceneGraphAPI::GetRelevantTransformComponent(SelectedEntity);
			const RowHandle UsedTransformRow = UsedTransform ? Compatibility->FindRowWithCompatibleObject(UsedTransform) : InvalidRowHandle;
			if (UsedTransformRow != InvalidRowHandle)
			{
				Context.AddColumns<FEntityComponentVisualizerReconcileTag>(UsedTransformRow);
			}
		}

		for (verse::component* const Component : Components)
		{
			const RowHandle ComponentRow = Compatibility->FindRowWithCompatibleObject(Component);
			if (ComponentRow != InvalidRowHandle)
			{
				Context.AddColumns<FEntityComponentVisualizerReconcileTag>(ComponentRow);
			}
		}
	}

	// True when the component should be visualized: its own row is selected, or its owning entity (or ancestors) is selected
	// Independent of selection add/remove ordering.
	bool IsComponentImpliedBySelection(IQueryContext& Context, const ICompatibilityProvider& Compatibility,
		verse::component& Component, RowHandle ComponentRow)
	{
		if (Context.HasColumn<FTypedElementSelectionColumn>(ComponentRow))
		{
			return true;
		}

		verse::entity* const OwningEntity = Component.GetEntity();
		if (OwningEntity == nullptr)
		{
			return false;
		}

		const auto IsEntityRowSelected = [&Context, &Compatibility](const verse::entity* Entity)
		{
			const RowHandle EntityRow = Compatibility.FindRowWithCompatibleObject(Entity);
			return EntityRow != InvalidRowHandle && Context.HasColumn<FTypedElementSelectionColumn>(EntityRow);
		};

		if (IsEntityRowSelected(OwningEntity))
		{
			return true;
		}

		bool bAncestorSelected = false;
		FForEachEntityHelper::ForEachAncestorEntity(OwningEntity,
			[&bAncestorSelected, &IsEntityRowSelected](TNotNull<verse::entity*> Ancestor)
			{
				if (IsEntityRowSelected(Ancestor))
				{
					bAncestorSelected = true;
					return false;
				}

				return true;
			});
		if (bAncestorSelected)
		{
			return true;
		}

		// A transform component's icon also stands for the descendants using it.
		bool bSharingEntitySelected = false;
		if (const verse::transform_component* const Transform = Cast<verse::transform_component>(&Component))
		{
			ForEachEntitySharingTransform(*Transform,
				[&bSharingEntitySelected, &IsEntityRowSelected](const verse::entity& SharingEntity)
				{
					bSharingEntitySelected = IsEntityRowSelected(&SharingEntity);
					return !bSharingEntitySelected;
				});
		}
		return bSharingEntitySelected;
	}

	void MarkDefaultComponentIconDirtyForObject(const UObject* EntityOrComponent)
	{
		const verse::component* const Component = Cast<verse::component>(EntityOrComponent);
		MarkDefaultComponentIconDirty(Component ? Component->GetEntity() : Cast<verse::entity>(EntityOrComponent));
	}

	// UVisualizerTool matches visualizers to its world via FTypedElementWorldColumn.
	// Compatibility rows may already carry it; if missing and the component has a world, add it.
	// Returns false when the row ends up without one.
	bool AddWorldColumnIfMissing(IQueryContext& Context, RowHandle Row, const verse::component& Component)
	{
		if (Context.HasColumn<FTypedElementWorldColumn>(Row))
		{
			return true;
		}

		if (UWorld* const World = Component.GetWorld())
		{
			Context.AddColumn(Row, FTypedElementWorldColumn{ .World = World });
			return true;
		}

		return false;
	}
}

} // namespace UE::InteractiveVisualizers::Entity

void UEntityComponentVisualizerDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::InteractiveVisualizers::Entity;
	using namespace ComponentVisualizerFactoryLocals;

	const IConsoleVariable* const EnableITFVisualizerCVar = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::EnableITFVisualizerCVarName);
	if (EnableITFVisualizerCVar == nullptr || !EnableITFVisualizerCVar->GetBool())
	{
		return;
	}

	StartupDefaultComponentIcons();

	// On component creation: flag the row dirty.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark component visualizer dirty on creation"),
			FObserver::OnAdd<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle ComponentRow)
			{
				Context.AddColumns<FEntityComponentVisualizerReconcileTag>(ComponentRow);
			})
		.Compile());

	// On selection: flag the implied component rows dirty.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark component visualizer dirty on selection"),
			FObserver::OnAdd<FTypedElementSelectionColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle /*SelectedRow*/, const FTypedElementUObjectColumn& ObjectColumn)
			{
				MarkImpliedComponentsDirty(Context, ObjectColumn.Object.Get());
			})
		.Compile());

	// On deselection: flag the same rows dirty so the processor re-evaluates them.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark component visualizer dirty on deselection"),
			FObserver::OnRemove<FTypedElementSelectionColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle /*SelectedRow*/, const FTypedElementUObjectColumn& ObjectColumn)
			{
				MarkImpliedComponentsDirty(Context, ObjectColumn.Object.Get());
			})
		.Compile());

	// Reconcile after selection settles, draining the dirty tag. Converges the visualizer column to
	// the committed selection, dispatching to the concrete visualizer via the provider registry.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Reconcile component visualizer"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				const ICompatibilityProvider* const Compatibility =
					GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
				verse::component* const Component = Cast<verse::component>(ObjectColumn.Object.Get());
				const FComponentVisualizerProviderRegistry& Registry = FComponentVisualizerProviderRegistry::Get();

				// Simulate draws game worlds with editor show flags.
				const UWorld* const World = Component ? Component->GetWorld() : nullptr;
				const bool bIsInGameWorld = World != nullptr && World->IsGameWorld();

				// Column adds are deferred, HasColumn does not see them.
				bool bWorldColumnEnsured = false;
				if (Component != nullptr && !bIsInGameWorld && !Context.HasColumn<FITFPersistentVisualizerColumn>(Row))
				{
					// Skipped without a world: the tool never draws such rows, and adding the column would stop later retries.
					TSharedPtr<UE::InteractiveVisualizers::IVisualizer> PersistentVisualizer = Registry.MakePersistentVisualizer(Row, *Component);
					if (PersistentVisualizer && AddWorldColumnIfMissing(Context, Row, *Component))
					{
						bWorldColumnEnsured = true;
						Context.AddColumn(Row, FITFPersistentVisualizerColumn{ .Visualizer = PersistentVisualizer });

						// A provider's icon replaces the default one.
						MarkDefaultComponentIconDirty(Component->GetEntity());
					}
				}

				const bool bDesired = Component != nullptr && !bIsInGameWorld && Compatibility != nullptr
					&& IsComponentImpliedBySelection(Context, *Compatibility, *Component, Row);
				const bool bHasVisualizer = Context.HasColumn<FITFVisualizerColumn>(Row);
				if (bDesired && !bHasVisualizer)
				{
					if (TSharedPtr<UE::InteractiveVisualizers::IVisualizer> Visualizer = Registry.MakeVisualizer(Row, *Component))
					{
						if (!bWorldColumnEnsured)
						{
							AddWorldColumnIfMissing(Context, Row, *Component);
						}

						Context.AddColumn(Row, FITFVisualizerColumn{ .Visualizer = Visualizer });
					}
				}
				else if (!bDesired && bHasVisualizer)
				{
					Context.RemoveColumns<FITFVisualizerColumn>(Row);
				}

				if (bDesired)
				{
					Context.AddColumns<FEntityComponentVisualizerSelectedTag>(Row);
				}
				else
				{
					Context.RemoveColumns<FEntityComponentVisualizerSelectedTag>(Row);
				}

				// Reconciled - drop the dirty marker so this row is skipped until it is marked dirty again.
				Context.RemoveColumns<FEntityComponentVisualizerReconcileTag>(Row);
			})
		.Where()
			.All<FEntityComponentVisualizerReconcileTag>()
		.Compile());

	// New rows carry the sync tag, and so do the rows of an entity that is initialized again after an edit.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark default component icon dirty on sync from world"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				MarkDefaultComponentIconDirtyForObject(ObjectColumn.Object.Get());

				// A reparented entity has other ancestors, selected or not.
				if (Context.HasColumn<FEntityComponentTag>(Row))
				{
					Context.AddColumns<FEntityComponentVisualizerReconcileTag>(Row);
				}
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
			.Any<FEntityTag, FEntityComponentTag>()
		.Compile());

	// Hiding an entity or a component changes what the transform it uses shows.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark default component icon dirty on editor visibility change"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				MarkDefaultComponentIconDirtyForObject(ObjectColumn.Object.Get());
			})
		.Where()
			.All<FVisibilityChangedTag>()
			.Any<FEntityTag, FEntityComponentTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark default component icon dirty on persistent visualizer removal"),
			FObserver::OnRemove<FITFPersistentVisualizerColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				const verse::component* const Component = Cast<verse::component>(ObjectColumn.Object.Get());
				MarkDefaultComponentIconDirty(Component ? Component->GetEntity() : nullptr);
			})
		.Where()
			.All<FEntityComponentTag>()
		.Compile());

	// The removed component may already be detached, so its entity is found through the row hierarchy.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark default component icon dirty on component removal"),
			FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle ComponentRow)
			{
				MarkDefaultComponentIconDirtyForRow(Context.GetParentRow(ComponentRow));
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Compile());
}
