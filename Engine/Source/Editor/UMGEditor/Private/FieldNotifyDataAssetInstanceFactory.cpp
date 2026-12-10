// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FieldNotifyDataAssetInstanceFactory.h"

#include "Blueprint/FieldNotifyDataAsset.h"
#include "UMGEditorModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FieldNotifyDataAssetInstanceFactory)

UFieldNotifyDataAssetInstanceFactory::UFieldNotifyDataAssetInstanceFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UFieldNotifyDataAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UFieldNotifyDataAssetInstanceFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	// The instance takes its parent's class, not the requested base class, so bindings typed to that class accept it.
	UClass* InstanceClass = InitialParent ? InitialParent->GetClass() : Class;
	if (InstanceClass == nullptr || InstanceClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE_LOGF(LogUMGEditor, Warning, "Data asset instance '%ls' was not created: it needs a parent asset to take its class from.", *Name.ToString());
		return nullptr;
	}

	UFieldNotifyDataAsset* NewAsset = NewObject<UFieldNotifyDataAsset>(InParent, InstanceClass, Name, Flags | RF_Transactional);
	if (NewAsset == nullptr)
	{
		UE_LOGF(LogUMGEditor, Warning, "Data asset instance '%ls' of class '%ls' could not be created in '%ls'.", *Name.ToString(), *InstanceClass->GetName(), *GetPathNameSafe(InParent));
		return nullptr;
	}

	NewAsset->SetParentAsset(InitialParent);
	return NewAsset;
}

bool UFieldNotifyDataAssetInstanceFactory::ShouldShowInNewMenu() const
{
	// Instances are created from a parent's context menu, where the parent is known.
	return false;
}
