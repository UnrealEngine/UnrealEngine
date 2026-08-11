// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityDetailsFilter.h"

#include "CardLayoutCvar.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityProxyActor.h"
#include "SceneGraphEditorUtil.h"
#include "IVerseAccessSpecifierProvider.h"
#include "UObject/Class.h"

FEntityDetailsViewObjectFilter::FEntityDetailsViewObjectFilter(EComponentRedirection InComponentRedirection)
: ComponentRedirection(InComponentRedirection)
{
	EntityDisplayManager = MakeShared<FEntityDetailsDisplayManager>();
	DisplayManager = EntityDisplayManager;
}

TArray<FDetailsViewObjectRoot> FEntityDetailsViewObjectFilter::FilterObjects(const TArray<UObject*>& SourceObjects)
{
	// this should always be valid while running, ensuring no crash during shutdown
	if (!EntityDisplayManager.IsValid())
	{
		return {};
	}
	FMemMark MemMark(FMemStack::Get());

	if (UE::Editor::SceneGraph::IsCardlayoutEnabled())
	{
		return FilterObjects_CardLayoutEnabled(SourceObjects);
	}
	else
	{
		return FilterObjects_CardLayoutDisabled(SourceObjects);
	}
}

TArray<FDetailsViewObjectRoot> FEntityDetailsViewObjectFilter::FilterObjects_CardLayoutEnabled(const TArray<UObject*>& SourceObjects)
{
	TArray<FDetailsViewObjectRoot> Roots;
	EntityDisplayManager->SetIsDisplayingEntity(false);
	if (SourceObjects.IsEmpty())
	{
		return Roots;
	}

	// Helper that sees if the object is an entity or a proxy for an entity
	auto TryToGetEntity = [](UObject* Object) -> verse::entity*
	{
		verse::entity* Entity = Cast<verse::entity>(Object);
		if (Entity)
		{
			return Entity;
		}
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (const AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(Object))
			{
				return Proxy->GetEntity();
			}
		}

		// Not an entity
		return nullptr;
	};

	if (SourceObjects.Num() == 1)
	{
		if (verse::entity* Entity = TryToGetEntity(SourceObjects[0]))
		{
			FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
			const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
			TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();

			using namespace UE::Editor::DataStorage;
			ICoreProvider* CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			const RowHandle EditingScopeRow = Scope::GetCurrentScope();

			EntityDisplayManager->SetIsDisplayingEntity(true);
			EntityDisplayManager->SetEntity( Entity );
			Roots.Emplace(Entity);

			FForEachEntityComponentHelper::ForEachComponent(Entity,
				[EntityDisplayManager = EntityDisplayManager, &Roots, &GlobalClassFilter, &ClassFilterFuncs, CoreProvider, EditingScopeRow](TNotNull<verse::component*> Component)
			{
				const UClass* ComponentClass = Component->GetClass();
				const bool bIsHidden = ComponentClass->HasAnyClassFlags(CLASS_Hidden);

				FClassViewerInitializationOptions ClassViewerOptions = {};
				const bool bPassesClassViewerFilter = !GlobalClassFilter.IsValid() || GlobalClassFilter->IsClassAllowed(ClassViewerOptions, ComponentClass, ClassFilterFuncs);

				bool bIsVerseAccessible = true;
				if (CoreProvider != nullptr)
				{
					const UE::Editor::DataStorage::RowHandle ComponentRow = CoreProvider->LookupMappedRow(
						ICompatibilityProvider::ObjectMappingDomain,
						UE::Editor::DataStorage::FMapKey(static_cast<verse::component*>(Component)));
					const UE::Editor::DataStorage::RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*CoreProvider, EditingScopeRow, ComponentRow);
					bIsVerseAccessible = UE::SceneGraphEditorUtil::CanReadValueFieldFromScope(*CoreProvider, ScopeVerseRow, ComponentRow, UE::Editor::DataStorage::EAccessResult::Partial);
				}

				if (!bIsHidden && bPassesClassViewerFilter && bIsVerseAccessible)
				{
					EntityDisplayManager->AddComponentToDisplay(Component);
					Roots.Emplace(Component);
				}

				return true;
			});

		}
		else if (UEntityProxyActorComponent* ProxyComp =
			UE::SceneGraph::AreEntityProxyActorsEnabled() ? Cast<UEntityProxyActorComponent>(SourceObjects[0]) : nullptr)
		{
			TObjectPtr<verse::component> Component = ProxyComp->GetEntityComponent();
			if (!Component.GetClass()->HasAnyClassFlags(CLASS_Hidden))
			{
				Roots.Emplace(Component);
			}
		}
		else
		{
			UObject* Object = SourceObjects[0];
			if (!Object->GetClass()->HasAnyClassFlags(CLASS_Hidden))
			{
				Roots.Emplace(Object);
			}
		}
	}
	else
	{
		TArray<UObject*> ObjectsWithEntitiesSubstituted;
		for (UObject* SourceObject : SourceObjects)
		{
			verse::entity* Entity = TryToGetEntity(SourceObject);
			ObjectsWithEntitiesSubstituted.Add(Entity ? Entity : SourceObject);
		}

		Roots.Emplace(MoveTemp(ObjectsWithEntitiesSubstituted));
	}

	return Roots;
}

TArray<FDetailsViewObjectRoot> FEntityDetailsViewObjectFilter::FilterObjects_CardLayoutDisabled(const TArray<UObject*>& SourceObjects)
{
	// Helper that gets the entity even if the EntityProxyActor is passed in
	auto ResolveEntity = [](UObject* Object) -> verse::entity*
	{
		verse::entity* Entity = Cast<verse::entity>(Object);
		if (Entity)
		{
			return Entity;
		}

		if (const AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(Object))
		{
			return Proxy->GetEntity();
		}

		// Not an entity
		return nullptr;
	};
	
	TArray<FDetailsViewObjectRoot> Roots;
	if (SourceObjects.IsEmpty())
	{
		return Roots;
	}

	// Check if all objects are entities or not entities.  Heterogenous types not allowed
	TArray<verse::entity*> Entities;
	Entities.Reserve(SourceObjects.Num());
	for (UObject* SourceObject : SourceObjects)
	{
		verse::entity* Entity = ResolveEntity(SourceObject);
		if (Entity)
		{
			Entities.Add(Entity);
		}
	}
	
	if (Entities.IsEmpty() || /*None Are Entities*/
		Entities.Num() == SourceObjects.Num() /* All are entities */ )
	{
		FDetailsViewObjectRoot& Root = Roots.Emplace_GetRef();
		Root.Objects.SetNumUninitialized(SourceObjects.Num());
		for (int32 Index = 0, End = Root.Objects.Num(); Index < End; ++Index)
		{
			Root.Objects[Index] = SourceObjects[Index];
		}

		// Narrow the displayed class to the nearest ancestor the current editing scope may see.
		if (UE::SceneGraphEditorUtil::AreAccessSpecifiersEnforced())
		{
			using namespace UE::Editor::DataStorage;
			if (ICoreProvider* CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				const RowHandle ClampEditingScopeRow = Scope::GetCurrentScope();
				const UClass* CommonVisibleClass = nullptr;
				bool bAllResolved = true;
				bool bAnyPartial = false;

				for (UObject* Object : Root.Objects)
				{
					if (Object == nullptr)
					{
						bAllResolved = false;
						break;
					}

					verse::entity* const ResolvedEntity = ResolveEntity(Object);
					if (ResolvedEntity == nullptr && !Object->IsA<verse::component>())
					{
						bAllResolved = false;
						break;
					}
					UObject* const KeyObject = ResolvedEntity ? static_cast<UObject*>(ResolvedEntity) : Object;

					const RowHandle ValueRow = CoreProvider->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(KeyObject));
					const RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*CoreProvider, ClampEditingScopeRow, ValueRow);
					const FVerseAccessResult Visible = UE::SceneGraphEditorUtil::ResolveVisibleTypeFromScope(*CoreProvider, ScopeVerseRow, ValueRow);

					if (Visible.VisibleClass == nullptr)
					{
						bAllResolved = false;
						break;
					}
					bAnyPartial |= (Visible.Result == EAccessResult::Partial);
					CommonVisibleClass = CommonVisibleClass
						? UClass::FindCommonBase(const_cast<UClass*>(CommonVisibleClass), const_cast<UClass*>(Visible.VisibleClass))
						: Visible.VisibleClass;
				}

				if (bAllResolved && bAnyPartial && CommonVisibleClass != nullptr)
				{
					Root.DisplayClassOverride = CommonVisibleClass;
				}
			}
		}

		if (SourceObjects.Num() == 1)
		{
			if (verse::entity* const Entity = ResolveEntity(SourceObjects[0]))
			{
				FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
				const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
				TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();

				using namespace UE::Editor::DataStorage;
				ICoreProvider* CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				const RowHandle EditingScopeRow = Scope::GetCurrentScope();

				EntityDisplayManager->SetIsDisplayingEntity(false);		// Don't display the card layout
				EntityDisplayManager->SetEntity(Entity);

				FForEachEntityComponentHelper::ForEachComponent(Entity,
					[EntityDisplayManager = EntityDisplayManager, &GlobalClassFilter, &ClassFilterFuncs, CoreProvider, EditingScopeRow](TNotNull<verse::component*> Component)
					{
						const UClass* ComponentClass = Component->GetClass();
						const bool bIsHidden = ComponentClass->HasAnyClassFlags(CLASS_Hidden);

						FClassViewerInitializationOptions ClassViewerOptions = {};
						const bool bPassesClassViewerFilter = !GlobalClassFilter.IsValid() || GlobalClassFilter->IsClassAllowed(ClassViewerOptions, ComponentClass, ClassFilterFuncs);

						bool bIsVerseAccessible = true;
						if (CoreProvider != nullptr)
						{
							const UE::Editor::DataStorage::RowHandle ComponentRow = CoreProvider->LookupMappedRow(
								ICompatibilityProvider::ObjectMappingDomain,
								UE::Editor::DataStorage::FMapKey(static_cast<verse::component*>(Component)));
							const UE::Editor::DataStorage::RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*CoreProvider, EditingScopeRow, ComponentRow);
							bIsVerseAccessible = UE::SceneGraphEditorUtil::CanReadValueFieldFromScope(*CoreProvider, ScopeVerseRow, ComponentRow, UE::Editor::DataStorage::EAccessResult::Partial);
						}

						if (!bIsHidden && bPassesClassViewerFilter && bIsVerseAccessible)
						{
							EntityDisplayManager->AddComponentToDisplay(Component);
						}

						return true;
					});
			}
		}

	}

	return Roots;
}



