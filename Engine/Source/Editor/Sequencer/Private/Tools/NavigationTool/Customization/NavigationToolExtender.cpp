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

FName FNavigationToolExtender::GetToolInstanceName(const INavigationTool& InTool)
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

bool FNavigationToolExtender::RegisterToolProvider(const TSharedRef<INavigationTool>& InTool
	, const TSharedRef<FNavigationToolProvider>& InProvider)
{
	FNavigationToolExtender& ThisInstance = Get();
	INavigationTool& RawToolRef = *InTool;

	// Check if provider already exists for this tool
	const FName Identifier = InProvider->GetIdentifier();
	if (const TSharedPtr<FNavigationToolProvider> Provider = FindToolProvider(RawToolRef, Identifier))
	{
		return false;
	}

	// Add the provider if an entry for this tool already exists
	if (FNavigationToolProviderEntry* const Entry = FindToolProvidersEntry(RawToolRef))
	{
		Entry->WeakProviders.Add(InProvider);
		UE_LOG(LogSequencer, Warning, TEXT("Found Registered Navigation Tool Provider: %s"), *InProvider->GetIdentifier().ToString());

		if (const TSharedPtr<FUICommandList> BaseCommandList = InTool->GetBaseCommandList())
		{
			InProvider->BindCommands(BaseCommandList.ToSharedRef());
		}
		InProvider->OnRegistered();

		ThisInstance.ProvidersChangedDelegate.Broadcast(InTool, InProvider, ENavigationToolProvidersChangeType::Add);

		return true;
	}

	// Find and verify the tool instance name
	const FName ToolInstanceName = GetToolInstanceName(RawToolRef);

	if (ToolInstanceName.IsNone())
	{
		UE_LOG(LogSequencer, Error, TEXT("Invalid Navigation Tool Instance Name"));
		return false;
	}

	// Add new tool entry
	FNavigationToolProviderEntry NewEntry(InTool, { InProvider });

	ThisInstance.ToolProviders.Add(MoveTemp(NewEntry));
	UE_LOG(LogSequencer, Log, TEXT("Navigation Tool Provider Registered: %s"), *ToolInstanceName.ToString());

	if (const TSharedPtr<FUICommandList> BaseCommandList = InTool->GetBaseCommandList())
	{
		InProvider->BindCommands(BaseCommandList.ToSharedRef());
	}
	InProvider->OnRegistered();

	ThisInstance.ProvidersChangedDelegate.Broadcast(InTool, InProvider, ENavigationToolProvidersChangeType::Add);

	return true;
}

bool FNavigationToolExtender::RegisterOnlyToolProvider(const TSharedRef<INavigationTool>& InTool,
	const TSharedRef<FNavigationToolProvider>& InProvider)
{
	UnregisterAllToolProviders(InTool);

	return RegisterToolProvider(InTool, InProvider);
}

bool FNavigationToolExtender::UnregisterToolProvider(const TSharedRef<INavigationTool>& InTool, const FName InProviderId)
{
	FNavigationToolExtender& ThisInstance = Get();

	for (TSet<FNavigationToolProviderEntry>::TIterator EntryIter(ThisInstance.ToolProviders); EntryIter; ++EntryIter)
	{
		FNavigationToolProviderEntry& Entry = *EntryIter;

		if (const TSharedPtr<INavigationTool> Tool = Entry.WeakTool.Pin())
		{
			if (Tool.ToSharedRef() == InTool)
			{
				for (TSet<TWeakPtr<FNavigationToolProvider>>::TIterator ProviderIter(Entry.WeakProviders); ProviderIter; ++ProviderIter)
				{
					if (const TSharedPtr<FNavigationToolProvider> Provider = ProviderIter->Pin())
					{
						if (Provider->GetIdentifier() == InProviderId)
						{
							Provider->OnUnregistered();

							ThisInstance.ProvidersChangedDelegate.Broadcast(InTool, Provider.ToSharedRef(), ENavigationToolProvidersChangeType::Remove);

							UE_LOG(LogSequencer, Log, TEXT("Navigation Tool Provider Unregistered: %s"), *Provider->GetIdentifier().ToString());

							ProviderIter.RemoveCurrent();

							return true;
						}
					}
					else
					{
						ProviderIter.RemoveCurrent();
					}
				}
			}
		}
	}

	return false;
}

void FNavigationToolExtender::UnregisterAllToolProviders(const TSharedRef<INavigationTool>& InTool)
{
	FNavigationToolExtender& ThisInstance = Get();

	for (TSet<FNavigationToolProviderEntry>::TIterator EntryIter(ThisInstance.ToolProviders); EntryIter; ++EntryIter)
	{
		FNavigationToolProviderEntry& Entry = *EntryIter;

		if (const TSharedPtr<INavigationTool> Tool = Entry.WeakTool.Pin())
		{
			if (Tool.ToSharedRef() == InTool)
			{
				for (TSet<TWeakPtr<FNavigationToolProvider>>::TIterator ProviderIter(Entry.WeakProviders); ProviderIter; ++ProviderIter)
				{
					if (const TSharedPtr<FNavigationToolProvider> Provider = ProviderIter->Pin())
					{
						Provider->OnUnregistered();

						ThisInstance.ProvidersChangedDelegate.Broadcast(InTool, Provider.ToSharedRef(), ENavigationToolProvidersChangeType::Remove);

						UE_LOG(LogSequencer, Log, TEXT("Navigation Tool Provider Unregistered: %s"), *Provider->GetIdentifier().ToString());
					}

					ProviderIter.RemoveCurrent();
				}
			}
		}
	}
}

FNavigationToolExtender::FNavigationToolProviderEntry* FNavigationToolExtender::FindToolProvidersEntry(const INavigationTool& InTool)
{
	FNavigationToolExtender& ThisInstance = Get();

	for (TSet<FNavigationToolProviderEntry>::TIterator EntryIter(ThisInstance.ToolProviders); EntryIter; ++EntryIter)
	{
		FNavigationToolProviderEntry& Entry = *EntryIter;

		if (const TSharedPtr<INavigationTool> Tool = Entry.WeakTool.Pin())
		{
			if (Tool.Get() == &InTool)
			{
				return &Entry;
			}
		}
	}

	return nullptr;
}

TSharedPtr<FNavigationToolProvider> FNavigationToolExtender::FindToolProvider(const INavigationTool& InTool, const FName InProviderId)
{
	if (FNavigationToolProviderEntry* const Entry = FindToolProvidersEntry(InTool))
	{
		for (TSet<TWeakPtr<FNavigationToolProvider>>::TIterator ProviderIter(Entry->WeakProviders); ProviderIter; ++ProviderIter)
		{
			if (const TSharedPtr<FNavigationToolProvider> Provider = ProviderIter->Pin())
			{
				if (Provider->GetIdentifier() == InProviderId)
				{
					return Provider;
				}
			}
		}
	}

	return nullptr;
}

bool FNavigationToolExtender::FindToolProviders(const INavigationTool& InTool
	, TSet<TWeakPtr<FNavigationToolProvider>>& OutProviders)
{
	if (const FNavigationToolProviderEntry* const Entry = FindToolProvidersEntry(InTool))
	{
		OutProviders.Append(Entry->WeakProviders);
		return true;
	}
	return false;
}

void FNavigationToolExtender::ForEachProvider(const TFunction<bool(INavigationTool& InTool
	, const TSharedRef<FNavigationToolProvider>& InProvider)>& InPredicate)
{
	for (TSet<FNavigationToolProviderEntry>::TIterator EntryIter(Get().ToolProviders); EntryIter; ++EntryIter)
	{
		FNavigationToolProviderEntry& Entry = *EntryIter;

		const TSharedPtr<INavigationTool> Tool = Entry.WeakTool.Pin();
		if (!Tool.IsValid())
		{
			EntryIter.RemoveCurrent();
			continue;
		}

		const TSharedRef<INavigationTool> ToolRef = Tool.ToSharedRef();

		for (TSet<TWeakPtr<FNavigationToolProvider>>::TIterator ProviderIter(Entry.WeakProviders); ProviderIter; ++ProviderIter)
		{
			if (const TSharedPtr<FNavigationToolProvider> Provider = ProviderIter->Pin())
			{
				// Stop processing if the function returns false
				if (!InPredicate(*ToolRef, Provider.ToSharedRef()))
				{
					return;
				}
			}
		}
	}
}

void FNavigationToolExtender::ForEachToolProvider(INavigationTool& InTool,
	const TFunction<bool(const TSharedRef<FNavigationToolProvider>& InProvider)>& InPredicate)
{
	FNavigationToolProviderEntry* const ToolEntry = Get().FindToolProvidersEntry(InTool);
	if (!ToolEntry)
	{
		return;
	}

	for (TSet<TWeakPtr<FNavigationToolProvider>>::TIterator ProviderIter(ToolEntry->WeakProviders); ProviderIter; ++ProviderIter)
	{
		if (const TSharedPtr<FNavigationToolProvider> Provider = ProviderIter->Pin())
		{
			// Stop processing if the function returns false
			if (!InPredicate(Provider.ToSharedRef()))
			{
				return;
			}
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
