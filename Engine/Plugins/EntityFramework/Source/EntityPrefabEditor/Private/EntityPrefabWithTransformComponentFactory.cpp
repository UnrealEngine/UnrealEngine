// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabWithTransformComponentFactory.h"

#include "ContentBrowserModule.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "IContentBrowserSingleton.h"
#include "TransformEntityComponent.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "HAL/IConsoleManager.h"
#include "SEntityPrefabPickerDialog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabWithTransformComponentFactory)

#define LOCTEXT_NAMESPACE "EntityPrefabWithTransformComponentFactory"

static bool bShowClassPickerOnNewPrefab = true;
static FAutoConsoleVariableRef CVarShowClassPickerOnNewPrefab(
	TEXT("EntityPrefab.ShowClassPickerOnNewPrefab"),
	bShowClassPickerOnNewPrefab,
	TEXT("If true, show the entity/prefab class picker dialog when creating a new Entity Prefab asset. If false, skip the dialog and create an empty prefab."));

UEntityPrefabWithTransformComponentFactory::UEntityPrefabWithTransformComponentFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UEntityPrefab::StaticClass();
}

FString UEntityPrefabWithTransformComponentFactory::GetDefaultNewAssetName() const
{
	return TEXT("NewPrefab");
}

UObject* UEntityPrefabWithTransformComponentFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	UClass* const BlueprintParentClass = ParentEntityClass ? ParentEntityClass.Get() : verse::entity::StaticClass();
	UEntityPrefab* const EntityPrefab = CastChecked<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(BlueprintParentClass, InParent, Name, BPTYPE_Normal));

	verse::entity* const CDOEntity = GetMutableDefault<verse::entity>(EntityPrefab->GeneratedClass);
	checkf(CDOEntity, TEXT("Expected entity prefab '%s' to contain valid CDO entity."), *EntityPrefab->GetName());

	// Add a transform_component to every newly created entity prefab for user convenience.
	if (!UE::SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(CDOEntity))
	{
		UE_LOGF(LogEntity, Error, "Failed to add transform_component to new entity prefab '%ls'.", *EntityPrefab->GetName());
	}
	
	return EntityPrefab;
}

UObject* UEntityPrefabWithTransformComponentFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return FactoryCreateNew(Class, InParent, Name, Flags, Context, Warn, NAME_None);
}

FText UEntityPrefabWithTransformComponentFactory::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Entity Prefab");
}

void UEntityPrefabWithTransformComponentFactory::AddReferencedObjects(UObject * InThis, FReferenceCollector & Collector)
{
	UEntityPrefabWithTransformComponentFactory* const This = CastChecked<UEntityPrefabWithTransformComponentFactory>(InThis);
	TObjectPtr<UClass> ParentEntityClassPtr = This->ParentEntityClass.Get();
	Collector.AddReferencedObject(ParentEntityClassPtr);
	Super::AddReferencedObjects(InThis, Collector);
}

bool UEntityPrefabWithTransformComponentFactory::ConfigureProperties()
{
	// Reset any previous selection
	ParentEntityClass = nullptr;

	if (!bShowClassPickerOnNewPrefab)
	{
		// Skip the dialog and create an empty prefab.
		// FactoryCreateNew will default to verse::entity::StaticClass().
		return true;
	}

	UClass* ChosenClass = nullptr;
	bool bCreateEmpty = false;

	IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
	const FString DestinationPath = ContentBrowser.GetCurrentPath().GetInternalPathString();

	const bool bPressedOk = SEntityPrefabPickerDialog::PickEntityOrPrefab(DestinationPath, ChosenClass, bCreateEmpty);

	if (bPressedOk)
	{
		if (bCreateEmpty)
		{
			// User wants an empty prefab - ParentEntityClass stays nullptr,
			// FactoryCreateNew will default to verse::entity::StaticClass()
			ParentEntityClass = nullptr;
		}
		else
		{
			ParentEntityClass = ChosenClass;
		}
		return true;
	}

	return false;
}


#undef LOCTEXT_NAMESPACE
