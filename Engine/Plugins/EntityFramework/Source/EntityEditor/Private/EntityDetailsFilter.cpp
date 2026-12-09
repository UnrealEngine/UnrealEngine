// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityDetailsFilter.h"

#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityProxyActor.h"
#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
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

		// Narrow the displayed class to the nearest ancestor the editing scope, and any active preview, can see.
		using namespace UE::Editor::DataStorage;
		using namespace UE::EntityEditor::AccessSpecifier;
		ICoreProvider* CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const RowHandle EditingScopeRow = Scope::GetCurrentScope();
		if (CoreProvider && AreAccessSpecifiersEnforced(*CoreProvider, EditingScopeRow))
		{
			const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> PublishedAccessPreview = GetAccessPreview(*CoreProvider, EditingScopeRow);
			const FVerseAccessPreviewColumn AccessPreview = PublishedAccessPreview.HasValue() ? PublishedAccessPreview.GetValue() : FVerseAccessPreviewColumn();

			const UClass* CommonVisibleClass = nullptr;
			bool bAllResolved = true;
			bool bAnyAsSupertype = false;
			// Set when the common base is neither of the classes it came from.
			bool bCommonBaseMayBeUnreadable = false;
			bool bAnyVisibleToPreview = false;
			// The selected objects share an editing scope, so any of them gives its Verse path.
			RowHandle EditingScopeVerseRow = InvalidRowHandle;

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
				EditingScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*CoreProvider, EditingScopeRow, ValueRow);
				const FVerseAccessDecision EditingScopeDecision = CanReadValueFieldFromScope(*CoreProvider, EditingScopeVerseRow, ValueRow, EVisibleAs::Supertype);
				const FVerseAccessDecision PreviewDecision = AccessPreview.IsPreviewActive()
					? GetAccessPreviewDecision(*CoreProvider, EditingScopeRow, ValueRow, AccessPreview)
					: FVerseAccessDecision{};
				bAnyVisibleToPreview = bAnyVisibleToPreview || (AccessPreview.IsPreviewActive() && PreviewDecision.bAllowed);

				const UClass* ObjectVisibleClass = GetVisibleClass(EditingScopeDecision,
					AccessPreview.IsPreviewActive() ? &PreviewDecision : nullptr, KeyObject->GetClass());
				if (ObjectVisibleClass == nullptr)
				{
					bAllResolved = false;
					break;
				}
				bAnyAsSupertype |= ObjectVisibleClass != KeyObject->GetClass();
				if (CommonVisibleClass)
				{
					// FindCommonBase takes non-const classes but doesn't change them.
					const UClass* CommonBase = UClass::FindCommonBase(const_cast<UClass*>(CommonVisibleClass), const_cast<UClass*>(ObjectVisibleClass));
					bCommonBaseMayBeUnreadable = bCommonBaseMayBeUnreadable || (CommonBase != CommonVisibleClass && CommonBase != ObjectVisibleClass);
					CommonVisibleClass = CommonBase;
				}
				else
				{
					CommonVisibleClass = ObjectVisibleClass;
				}
			}

			if (bAllResolved && bCommonBaseMayBeUnreadable)
			{
				// Like GetVisibleClass, ignore a preview that can't see any of them.
				CommonVisibleClass = FindNearestReadableClass(*CoreProvider, CommonVisibleClass, EditingScopeVerseRow,
					bAnyVisibleToPreview ? AccessPreview.PreviewVerseRow : FTedsRowHandle{});
			}

			if (bAllResolved && (bAnyAsSupertype || bCommonBaseMayBeUnreadable) && CommonVisibleClass != nullptr)
			{
				Root.DisplayClassOverride = CommonVisibleClass;
			}
		}

		if (SourceObjects.Num() == 1)
		{
			if (verse::entity* const Entity = ResolveEntity(SourceObjects[0]))
			{
				FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
				const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
				TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();

				EntityDisplayManager->ClearDisplayedComponents();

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
							bIsVerseAccessible = UE::EntityEditor::AccessSpecifier::CanReadValueFieldFromScope(
								*CoreProvider, ScopeVerseRow, ComponentRow, UE::EntityEditor::AccessSpecifier::EVisibleAs::Supertype).bAllowed;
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



