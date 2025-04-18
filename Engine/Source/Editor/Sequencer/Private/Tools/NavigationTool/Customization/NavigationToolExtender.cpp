// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Customization/NavigationToolExtender.h"
#include "ISequencer.h"
#include "ISequencerModule.h"
#include "Modules/ModuleManager.h"
#include "SequencerLog.h"
#include "SequencerSettings.h"
#include "Tools/NavigationTool/Customization/NavigationToolIconCustomization.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolComponent.h"
#include "Tools/NavigationTool/NavigationToolCommands.h"
#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolExtender& FNavigationToolExtender::Get()
{
	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer"));
	return SequencerModule.GetNavigationToolExtender();
}

FNavigationToolExtender::FNavigationToolExtender()
{
	FNavigationToolCommands::Register();

	// @TODO: register item proxies?
	//ItemProxyRegistry.RegisterItemProxyWithDefaultFactory<FNavigationToolComponentProxy, 10>();
}

FNavigationToolExtender::~FNavigationToolExtender()
{
	FNavigationToolCommands::Unregister();
}

FName FNavigationToolExtender::GetToolInstanceId(const INavigationTool& InTool)
{
	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		const USequencerSettings* const SequencerSettings = Sequencer->GetSequencerSettings();
		if (IsValid(SequencerSettings))
		{
			return *SequencerSettings->GetName();
		}
	}
	return NAME_None;
}

bool FNavigationToolExtender::RegisterToolProvider(const FName InToolId
	, const TSharedRef<FNavigationToolProvider>& InProvider)
{
	if (InToolId.IsNone())
	{
		UE_LOG(LogSequencer, Error, TEXT("Invalid Navigation Tool Instance Name"));
		return false;
	}

	// Check if provider already exists for this tool
	const FName Identifier = InProvider->GetIdentifier();
	if (const TSharedPtr<FNavigationToolProvider> Provider = FindToolProvider(InToolId, Identifier))
	{
		// Unregister old tool provider and continue to register new provider
		UnregisterToolProvider(InToolId, Identifier);
	}

	FNavigationToolExtender& ThisInstance = Get();

	// Add the provider if an entry for this tool already exists
	if (TSet<TSharedRef<FNavigationToolProvider>>* const Providers = FindToolProviders(InToolId))
	{
		Providers->Add(InProvider);
		UE_LOG(LogSequencer, Log, TEXT("Navigation Tool Instance '%s' AND Provider '%s' Registered")
			, *InToolId.ToString(), *InProvider->GetIdentifier().ToString());

		ThisInstance.ProvidersChangedDelegate.Broadcast(InToolId, InProvider, ENavigationToolProvidersChangeType::Add);

		return true;
	}

	// Add new tool entry
	ThisInstance.ToolProviders.Add(InToolId, { InProvider });
	UE_LOG(LogSequencer, Log, TEXT("Navigation Tool Instance '%s' Provider '%s' Registered")
		, *InToolId.ToString(), *InProvider->GetIdentifier().ToString());

	ThisInstance.ProvidersChangedDelegate.Broadcast(InToolId, InProvider, ENavigationToolProvidersChangeType::Add);

	return true;
}

bool FNavigationToolExtender::UnregisterToolProvider(const FName InToolId, const FName InProviderId)
{
	TSet<TSharedRef<FNavigationToolProvider>>* const Providers = FindToolProviders(InToolId);
	if (!Providers)
	{
		return false;
	}

	FNavigationToolExtender& ThisInstance = Get();

	for (const TSharedRef<FNavigationToolProvider>& Provider : *Providers)
	{
		if (Provider->GetIdentifier() == InProviderId)
		{
			UE_LOG(LogSequencer, Log, TEXT("Navigation Tool Provider Unregistered: %s"), *Provider->GetIdentifier().ToString());

			ThisInstance.ProvidersChangedDelegate.Broadcast(InToolId, Provider, ENavigationToolProvidersChangeType::Remove);

			ThisInstance.ToolProviders[InToolId].Remove(Provider);

			return true;
		}
	}

	return false;
}

TSet<TSharedRef<FNavigationToolProvider>>* FNavigationToolExtender::FindToolProviders(const FName InToolId)
{
	FNavigationToolExtender& ThisInstance = Get();

	if (!ThisInstance.ToolProviders.Contains(InToolId))
	{
		return nullptr;
	}

	return &ThisInstance.ToolProviders[InToolId];
}

TSharedPtr<FNavigationToolProvider> FNavigationToolExtender::FindToolProvider(const FName InToolId, const FName InProviderId)
{
	FNavigationToolExtender& ThisInstance = Get();

	if (!ThisInstance.ToolProviders.Contains(InToolId))
	{
		return nullptr;
	}

	for (const TSharedRef<FNavigationToolProvider>& Provider : ThisInstance.ToolProviders[InToolId])
	{
		if (Provider->GetIdentifier() == InProviderId)
		{
			return Provider;
		}
	}

	return nullptr;
}

bool FNavigationToolExtender::FindToolProviders(const FName InToolId
	, TSet<TSharedRef<FNavigationToolProvider>>& OutProviders)
{
	if (TSet<TSharedRef<FNavigationToolProvider>>* const Providers = FindToolProviders(InToolId))
	{
		OutProviders.Append(*Providers);
		return true;
	}
	return false;
}

void FNavigationToolExtender::ForEachProvider(const TFunction<bool(const FName InToolId
	, const TSharedRef<FNavigationToolProvider>& InProvider)>& InPredicate)
{
	for (const TPair<FName, TSet<TSharedRef<FNavigationToolProvider>>>& ProviderPair : Get().ToolProviders)
	{
		for (const TSharedRef<FNavigationToolProvider>& Provider : ProviderPair.Value)
		{
			// Stop processing if the function returns false
			if (!InPredicate(ProviderPair.Key, Provider))
			{
				return;
			}
		}
	}
}

void FNavigationToolExtender::ForEachToolProvider(const FName InToolId
	, const TFunction<bool(const TSharedRef<FNavigationToolProvider>& InProvider)>& InPredicate)
{
	TSet<TSharedRef<FNavigationToolProvider>> const* Providers = Get().FindToolProviders(InToolId);
	if (!Providers)
	{
		return;
	}

	for (const TSharedRef<FNavigationToolProvider>& Provider : *Providers)
	{
		// Stop processing if the function returns false
		if (!InPredicate(Provider))
		{
			return;
		}
	}
}

FSlateIcon FNavigationToolExtender::FindOverrideIcon(TSharedPtr<const FNavigationToolItem> InItem)
{
	FNavigationToolExtender& ThisInstance = Get();

	if (InItem.IsValid())
	{
		const TSharedPtr<INavigationToolIconCustomization> CustomizationToUse = ThisInstance.GetCustomizationForItem(InItem);

		if (CustomizationToUse.IsValid())
		{
			return CustomizationToUse->GetOverrideIcon(InItem);
		}
	}

	return FSlateIcon();
}

void FNavigationToolExtender::UnregisterOverriddenIcon_Internal(const FNavigationToolItemTypeId& InItemTypeId, const FName& InSpecializationIdentifier)
{
	FIconCustomizationKey Key;
	Key.ItemTypeId = InItemTypeId;
	Key.CustomizationSpecializationIdentifier = InSpecializationIdentifier;

	IconRegistry.Remove(Key);
}

void FNavigationToolExtender::RegisterOverridenIcon_Internal(const FNavigationToolItemTypeId& InItemTypeId, const TSharedRef<INavigationToolIconCustomization>& InNavigationToolIconCustomization)
{
	FIconCustomizationKey Key;
	Key.ItemTypeId = InItemTypeId;
	Key.CustomizationSpecializationIdentifier = InNavigationToolIconCustomization->GetToolItemIdentifier();

	if (!IconRegistry.Contains(Key))
	{
		IconRegistry.Add(Key, InNavigationToolIconCustomization);
	}
}

TSharedPtr<INavigationToolIconCustomization> FNavigationToolExtender::GetCustomizationForItem(const TSharedPtr<const FNavigationToolItem>& InItem) const
{
	// There is gonna always be just one icon customization that support the item since it checks specific thing for the SupportCustomization
	for (const TPair<FIconCustomizationKey, TSharedPtr<INavigationToolIconCustomization>>& IconCustomization : IconRegistry)
	{
		if (IconCustomization.Key.ItemTypeId == InItem->GetTypeId() && IconCustomization.Value->HasOverrideIcon(InItem))
		{
			return IconCustomization.Value;
		}
	}

	return nullptr;
}

}
