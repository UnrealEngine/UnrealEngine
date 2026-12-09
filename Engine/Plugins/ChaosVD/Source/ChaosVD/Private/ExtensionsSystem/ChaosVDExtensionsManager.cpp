// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	
	// We can't use EnumerateExtensions here as it iterates on AvailableExtensions
	// which is being modified by UnRegisterExtension, causing a crash
	TArray<TSharedRef<FChaosVDExtension>> AvailableExtensionsCopy;
	AvailableExtensions.GenerateValueArray(AvailableExtensionsCopy);
	for (TSharedRef<FChaosVDExtension> AvailableExtension : AvailableExtensionsCopy)
	{
		UnRegisterExtension(AvailableExtension);
	}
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

		UE_LOGF(LogChaosVDEditor, Log, "[%s] Registering CVD Extension [%ls] ...", __FUNCTION__, *ExtensionType.ToString());
	}
	else
	{
		UE_LOGF(LogChaosVDEditor, Warning, "[%s] CVD Extension [%ls] already registered (or another extension is using the same id). Skipping ...", __FUNCTION__, *ExtensionType.ToString());
	}
}

void FChaosVDExtensionsManager::UnRegisterExtension(const TSharedRef<FChaosVDExtension>& InExtension)
{
	FName ExtensionType = InExtension->GetExtensionType();
	AvailableExtensions.Remove(ExtensionType);

	ExtensionUnRegisteredEvent.Broadcast(InExtension);

	UE_LOGF(LogChaosVDEditor, Log, "[%s] UnRegistering CVD Extension [%ls] ...", __FUNCTION__, *ExtensionType.ToString());
}
