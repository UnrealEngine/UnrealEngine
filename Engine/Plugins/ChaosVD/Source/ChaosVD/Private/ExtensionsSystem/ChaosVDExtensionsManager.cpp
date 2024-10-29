// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExtensionsSystem/ChaosVDExtensionsManager.h"

#include "ChaosVDModule.h"
#include "Features/IModularFeatures.h"
#include "Misc/LazySingleton.h"

FChaosVDExtensionsManager::FChaosVDExtensionsManager()
{
}

FChaosVDExtensionsManager::~FChaosVDExtensionsManager()
{
	IModularFeatures::Get().OnModularFeatureRegistered().RemoveAll(this);
	IModularFeatures::Get().OnModularFeatureUnregistered().RemoveAll(this);
	
	EnumerateExtensions([this](const TSharedRef<FChaosVDExtension>& InExtension)
	{
		UnRegisterExtension(InExtension);

		return true;
	});
}

FChaosVDExtensionsManager& FChaosVDExtensionsManager::Get()
{
	return TLazySingleton<FChaosVDExtensionsManager>::Get();
}

void FChaosVDExtensionsManager::TearDown()
{
	TLazySingleton<FChaosVDExtensionsManager>::TearDown();
}

void FChaosVDExtensionsManager::RegisterExtension(const TSharedRef<FChaosVDExtension>& InExtension)
{
	FName ExtensionType = InExtension->GetExtensionType();
	if (ensure(!AvailableExtensions.Contains(ExtensionType)))
	{
		AvailableExtensions.Add(ExtensionType, InExtension);

		ExtensionRegisteredEvent.Broadcast(InExtension);

		UE_LOG(LogChaosVDEditor, Log, TEXT("[%s] Registering CVD Extension [%s] ..."), ANSI_TO_TCHAR(__FUNCTION__), *ExtensionType.ToString());
	}
	else
	{
		UE_LOG(LogChaosVDEditor, Warning, TEXT("[%s] CVD Extension [%s] already registered (or another extension is using the same id). Skipping ..."), ANSI_TO_TCHAR(__FUNCTION__), *ExtensionType.ToString());
	}
}

void FChaosVDExtensionsManager::UnRegisterExtension(const TSharedRef<FChaosVDExtension>& InExtension)
{
	FName ExtensionType = InExtension->GetExtensionType();
	AvailableExtensions.Remove(ExtensionType);
	
	ExtensionRegisteredEvent.Broadcast(InExtension);

	UE_LOG(LogChaosVDEditor, Log, TEXT("[%s] UnRegistering CVD Extension [%s] ..."), ANSI_TO_TCHAR(__FUNCTION__), *ExtensionType.ToString());
}
