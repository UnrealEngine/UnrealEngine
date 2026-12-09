// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreEntityObjectSchema.h"
// MovieScene
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "MovieSceneBindingReferences.h"
// Sequencer
#include "ISequencerModule.h"
// EntityFramework
#include "Entity.h"
#include "EntityProxyActor.h"
#include "SceneGraphUtil.h"
// ClassViewer
#include "ClassViewerModule.h"
#include "ClassViewerFilter.h"
// Slate
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
// TypedElementFramework
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
// UnrealEd
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "FCoreEntityObjectSchema"

namespace UE::Sequencer
{

UObject* FCoreEntityObjectSchema::GetParentObject(UObject* Object) const
{
	if (verse::component* Component = Cast<verse::component>(Object))
	{
		return Component->GetEntity();
	}

	return nullptr;
}

FObjectSchemaRelevancy FCoreEntityObjectSchema::GetRelevancy(const UObject* InObject) const
{
	//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
	// @todo: remove when proxy actors are removed
	if (Cast<const AEntityProxyActor>(InObject) != nullptr)
	{
		return FObjectSchemaRelevancy(AEntityProxyActor::StaticClass());
	}
	if (Cast<const UEntitySceneComponent>(InObject) != nullptr)
	{
		return FObjectSchemaRelevancy(UEntitySceneComponent::StaticClass());
	}
	//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
	

	if (Cast<const verse::entity>(InObject) != nullptr)
	{
		return FObjectSchemaRelevancy(verse::entity::StaticClass());
	}
	if (Cast<const verse::component>(InObject) != nullptr)
	{
		return FObjectSchemaRelevancy(verse::component::StaticClass());
	}
	return FObjectSchemaRelevancy();
}

TSharedPtr<FExtender> FCoreEntityObjectSchema::ExtendObjectBindingMenu(TSharedRef<FUICommandList> CommandList, TWeakPtr<ISequencer> WeakSequencer, TArrayView<UObject* const> ContextSensitiveObjects) const
{
	using namespace verse;

	TArray<entity*> Entities;
	for (UObject* Object : ContextSensitiveObjects)
	{
		if (entity* Entity = Cast<entity>(Object))
		{
			Entities.Add(Entity);
		}
	}

	if (Entities.Num() > 0)
	{
		TSharedRef<FExtender> AddTrackMenuExtender = MakeShared<FExtender>();
		AddTrackMenuExtender->AddMenuExtension(
			SequencerMenuExtensionPoints::AddTrackMenu_PropertiesSection,
			EExtensionHook::Before,
			CommandList,
			FMenuExtensionDelegate::CreateRaw(this, &FCoreEntityObjectSchema::HandleTrackMenuExtensionAddTrack, WeakSequencer, Entities));
		return AddTrackMenuExtender;
	}

	return nullptr;
}

void FCoreEntityObjectSchema::HandleTrackMenuExtensionAddTrack(FMenuBuilder& AddTrackMenuBuilder, TWeakPtr<ISequencer> WeakSequencer, TArray<verse::entity*> Entities) const
{
	using namespace verse;

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
	const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
	TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();
	FClassViewerInitializationOptions ClassViewerOptions = {};

	TSet<UClass*> AllComponentTypes;
	AddTrackMenuBuilder.BeginSection("Components", LOCTEXT("ComponentsSection", "Components"));
	{
		TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();

		for (TNotNull<verse::entity*> Entity : Entities)
		{
			FForEachEntityComponentHelper::ForEachComponent(Entity, [&](TNotNull<component*> Component){

				if (Sequencer->FindCachedObjectId(*Component, Sequencer->GetFocusedTemplateID()).IsValid())
				{
					return true;
				}

				UClass* ComponentClass = Component->GetClass();

				const bool bIsHidden          = ComponentClass->HasAnyClassFlags(CLASS_Hidden);
				const bool bPassesClassFilter = !GlobalClassFilter.IsValid() || GlobalClassFilter->IsClassAllowed(ClassViewerOptions, Component->GetClass(), ClassFilterFuncs);

				if (!bIsHidden && bPassesClassFilter)
				{
					AllComponentTypes.Add(ComponentClass);
				}

				return true;
			});
		}

		TArray<UClass*> SortedComponentTypes = AllComponentTypes.Array();
		Algo::SortBy(SortedComponentTypes, &UClass::GetFName, FNameLexicalLess());

		for (UClass* ComponentType : SortedComponentTypes)
		{
			FUIAction AddComponentAction(FExecuteAction::CreateSP(this, &FCoreEntityObjectSchema::HandleAddComponentActionExecute, TSubclassOf<component>(ComponentType), WeakSequencer, Entities));
			FText AddComponentLabel = FText::FromName(ComponentType->GetFName());
			FText AddComponentToolTip = FText::Format(LOCTEXT("ComponentToolTipFormat", "Add {0}"), AddComponentLabel);
			AddTrackMenuBuilder.AddMenuEntry(AddComponentLabel, AddComponentToolTip, FSlateIcon(), AddComponentAction);
		}
	}
	AddTrackMenuBuilder.EndSection();
}

void FCoreEntityObjectSchema::HandleAddComponentActionExecute(TSubclassOf<verse::component> ComponentType, TWeakPtr<ISequencer> WeakSequencer, TArray<verse::entity*> Entities) const
{
	using namespace verse;
	const FScopedTransaction Transaction(LOCTEXT("AddComponent", "Add Component"));

	TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	if (!Sequencer)
	{
		return;
	}

	for (entity* Entity : Entities)
	{
		component* Component = Entity->GetComponentByType(ComponentType);
		if (Component)
		{
			Sequencer->GetHandleToObject(Component);
		}
	}
}

UObject* FCoreEntityObjectSchema::GetRedirectedBoundObject(UObject* Object) const
{
	if (AEntityProxyActor* EntityActor = Cast<AEntityProxyActor>(Object))
	{
		return EntityActor->GetEntity();
	}
	return Object;
}

FText FCoreEntityObjectSchema::GetPrettyName(const UObject* Object) const
{
	using namespace UE::Editor::DataStorage;
	if (const verse::component* Component = Cast<verse::component>(Object))
	{
		return FText::FromName(Component->GetClass()->GetFName());
	}

	const ICompatibilityProvider* CompatibilityProvider = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider*          StorageProvider       = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (CompatibilityProvider && StorageProvider)
	{
		UE::Editor::DataStorage::RowHandle Row = CompatibilityProvider->FindRowWithCompatibleObject(Object);

		if (const FTypedElementLabelColumn* Label = StorageProvider->GetColumn<FTypedElementLabelColumn>(Row))
		{
			return FText::FromString(Label->Label);
		}
	}

	return FText::FromString(Object->GetName());
}

} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE