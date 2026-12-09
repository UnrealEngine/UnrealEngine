// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelEntityPrefabFactory.h"

#include "ContentBrowserModule.h"
#include "EntityPrefab.h"
#include "IContentBrowserSingleton.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelEntity.h"
#include "SLevelPrefabParentPickerDialog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LevelEntityPrefabFactory)

#define LOCTEXT_NAMESPACE "LevelEntityPrefabFactory"

ULevelEntityPrefabFactory::ULevelEntityPrefabFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UEntityPrefab::StaticClass();
}

bool ULevelEntityPrefabFactory::CanCreateNew() const
{
	return UE::LevelEntityStatics::bAllowLevelEntityPrefabs;
}

FString ULevelEntityPrefabFactory::GetDefaultNewAssetName() const
{
	return TEXT("NewLevelPrefab");
}

UObject* ULevelEntityPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	UClass* const BlueprintParentClass = ParentLevelPrefabClass ? ParentLevelPrefabClass.Get() : verse::level_entity::StaticClass();
	return CastChecked<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(BlueprintParentClass, InParent, Name, BPTYPE_Normal));
}

UObject* ULevelEntityPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return FactoryCreateNew(Class, InParent, Name, Flags, Context, Warn, NAME_None);
}

FText ULevelEntityPrefabFactory::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Level Prefab");
}

void ULevelEntityPrefabFactory::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	ULevelEntityPrefabFactory* const This = CastChecked<ULevelEntityPrefabFactory>(InThis);
	TObjectPtr<UClass> ParentLevelPrefabClassPtr = This->ParentLevelPrefabClass.Get();
	Collector.AddReferencedObject(ParentLevelPrefabClassPtr);
	Super::AddReferencedObjects(InThis, Collector);
}

bool ULevelEntityPrefabFactory::ConfigureProperties()
{
	ParentLevelPrefabClass = nullptr;

	IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
	const FString DestinationPath = ContentBrowser.GetCurrentPath().GetInternalPathString();

	// With no level prefab to derive from, there is nothing to pick.
	TArray<FLevelPrefabEntryPtr> ParentCandidates = SLevelPrefabParentPickerDialog::GatherParentCandidates(DestinationPath);
	if (ParentCandidates.IsEmpty())
	{
		return true;
	}

	UClass* ChosenClass = nullptr;
	if (!SLevelPrefabParentPickerDialog::PickParent(DestinationPath, MoveTemp(ParentCandidates), ChosenClass))
	{
		return false;
	}
	ParentLevelPrefabClass = ChosenClass;
	return true;
}

#undef LOCTEXT_NAMESPACE
