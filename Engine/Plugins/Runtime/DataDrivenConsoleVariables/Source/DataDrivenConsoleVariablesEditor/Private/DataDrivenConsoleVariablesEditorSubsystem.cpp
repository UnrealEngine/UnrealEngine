// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataDrivenConsoleVariablesEditorSubsystem.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DataConsoleVariableAsset.h"
#include "DataConsoleVariableDefinition.h"
#include "DataConsoleVariableRegistrar.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

bool UDataDrivenConsoleVariablesEditorSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return GIsEditor && !IsRunningCommandlet();
}

void UDataDrivenConsoleVariablesEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AssetListener.Start();

	InMemoryAssetDeletedHandle = FAssetRegistryModule::GetRegistry().OnInMemoryAssetDeleted().AddUObject(this, &UDataDrivenConsoleVariablesEditorSubsystem::OnInMemoryAssetDeleted);
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UDataDrivenConsoleVariablesEditorSubsystem::OnObjectPropertyChanged);
}

void UDataDrivenConsoleVariablesEditorSubsystem::Deinitialize()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	PropertyChangedHandle.Reset();

	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
	{
		AssetRegistryModule->Get().OnInMemoryAssetDeleted().Remove(InMemoryAssetDeletedHandle);
	}
	InMemoryAssetDeletedHandle.Reset();

	AssetListener.Stop();

	GDataConsoleVariableRegistrar.UnregisterAll();

	Super::Deinitialize();
}

void UDataDrivenConsoleVariablesEditorSubsystem::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	const UDataConsoleVariableAsset* Asset = Cast<UDataConsoleVariableAsset>(Object);
	if (Asset == nullptr)
	{
		return;
	}

	if (PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	// Skip re-registering on HelpText edits so the CVar value isn't reset.
	static const FName HelpTextName = GET_MEMBER_NAME_CHECKED(FDataConsoleVariableDefinition, HelpText);
	if (PropertyChangedEvent.GetPropertyName() == HelpTextName)
	{
		return;
	}

	GDataConsoleVariableRegistrar.SyncAsset(*Asset);
}

void UDataDrivenConsoleVariablesEditorSubsystem::OnInMemoryAssetDeleted(UObject* Object)
{
	if (const UDataConsoleVariableAsset* Asset = Cast<UDataConsoleVariableAsset>(Object))
	{
		GDataConsoleVariableRegistrar.UnregisterAsset(*Asset);
	}
}
