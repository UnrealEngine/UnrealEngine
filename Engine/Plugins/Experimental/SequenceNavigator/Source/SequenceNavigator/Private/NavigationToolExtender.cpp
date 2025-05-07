// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolExtender.h"
#include "Customization/INavigationToolIconCustomization.h"
#include "Features/IModularFeatures.h"
#include "INavigationTool.h"
#include "ISequencer.h"
#include "Items/NavigationToolComponent.h"
#include "Modules/ModuleManager.h"
#include "NavigationTool.h"
#include "NavigationToolCommands.h"
#include "NavigationToolStyle.h"
#include "Providers/NavigationToolProvider.h"
#include "SequenceNavigatorLog.h"
#include "SequencerSettings.h"

namespace UE::SequenceNavigator
{

FNavigationToolExtender& FNavigationToolExtender::Get()
{
	static FNavigationToolExtender Instance;
	return Instance;
}

FNavigationToolExtender::FNavigationToolExtender()
{
	FNavigationToolCommands::Register();

	IModularFeatures::Get().RegisterModularFeature(GetModularFeatureName(), this);

	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer"));

	SequencerCreatedHandle = SequencerModule.RegisterOnSequencerCreated(
		FOnSequencerCreated::FDelegate::CreateRaw(this, &FNavigationToolExtender::OnSequencerCreated));

	// @TODO: register item proxies?
	//ItemProxyRegistry.RegisterItemProxyWithDefaultFactory<FNavigationToolComponentProxy, 10>();
}

FNavigationToolExtender::~FNavigationToolExtender()
{
	FNavigationToolCommands::Unregister();

	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);

	if (FModuleManager::Get().IsModuleLoaded(TEXT("Sequencer")))
	{
		ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer"));

		SequencerModule.UnregisterOnSequencerCreated(SequencerCreatedHandle);
	}

	for (const TPair<FName, FNavigationToolInstance>& ToolInstance : ToolInstances)
	{
		RemoveSequencerToolBarExtension(ToolInstance.Value);
	}
}

void FNavigationToolExtender::OnSequencerCreated(const TSharedRef<ISequencer> InSequencer)
{
	const USequencerSettings* const SequencerSettings = InSequencer->GetSequencerSettings();
	const FName SettingsName = SequencerSettings ? SequencerSettings->GetFName() : NAME_None;

	if (SettingsName.IsNone())
	{
		return;
	}

	FNavigationToolInstance& ToolInstance = ToolInstances.FindOrAdd(SettingsName);

	ToolInstance.ToolId = SettingsName;
	ToolInstance.WeakSequencer = InSequencer;
	ToolInstance.ActivateSequenceHandle = InSequencer->OnActivateSequence().AddLambda(
		[this, SettingsName](FMovieSceneSequenceIDRef InSequenceId)
		{
			OnSequencerActivated(SettingsName, InSequenceId);
		});
	ToolInstance.SequencerClosedHandle = InSequencer->OnCloseEvent().AddLambda(
		[this, SettingsName](const TSharedRef<ISequencer> InSequencer)
		{
			OnSequencerClosed(SettingsName, InSequencer);
		});

	if (!ToolInstance.Instance.IsValid())
	{
		const TSharedPtr<FNavigationTool> NewInstance = MakeShared<FNavigationTool>(InSequencer);
		NewInstance->SetBaseCommandList(InSequencer->GetCommandBindings());
		NewInstance->Init();
		ToolInstance.Instance = NewInstance;
	}
}

void FNavigationToolExtender::OnSequencerActivated(const FName InToolId, FMovieSceneSequenceIDRef InSequenceId)
{
	if (GIsTransacting)
	{
		return;
	}

	FNavigationToolInstance* const ToolInstance = ToolInstances.Find(InToolId);
	if (!ToolInstance || !ToolInstance->WeakSequencer.IsValid())
	{
		return;
	}

	// Only care about root sequence changes
	const TSharedPtr<ISequencer> Sequencer = ToolInstance->WeakSequencer.Pin();
	if (!Sequencer.IsValid() || InSequenceId != Sequencer->GetRootTemplateID())
	{
		return;
	}

	if (!AnyProviderSupportsSequencer(InToolId, *Sequencer))
	{
		return;
	}

	for (const TSharedRef<FNavigationToolProvider>& Provider : ToolInstance->Providers)
	{
		Provider->Activate(*ToolInstance->Instance);
	}

	AddSequencerToolBarExtension(*ToolInstance);
}

void FNavigationToolExtender::OnSequencerClosed(const FName InToolId, const TSharedRef<ISequencer> InSequencer)
{
	FNavigationToolInstance* const ToolInstance = ToolInstances.Find(InToolId);
	if (!ToolInstance || !ToolInstance->WeakSequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = ToolInstance->WeakSequencer.Pin();
	if (!Sequencer.IsValid() || InSequencer != Sequencer)
	{
		return;
	}

	for (const TSharedRef<FNavigationToolProvider>& Provider : ToolInstance->Providers)
	{
		Provider->Deactivate(*ToolInstance->Instance);
	}

	InSequencer->OnCloseEvent().Remove(ToolInstance->SequencerClosedHandle);
	InSequencer->OnActivateSequence().Remove(ToolInstance->ActivateSequenceHandle);
	ToolInstance->SequencerClosedHandle.Reset();
	ToolInstance->ActivateSequenceHandle.Reset();

	if (ToolInstance->Instance.IsValid())
	{
		ToolInstance->Instance->Shutdown();
		ToolInstance->Instance.Reset();
	}

	ToolInstance->WeakSequencer.Reset();
}

FName FNavigationToolExtender::GetModularFeatureName()
{
	static FName FeatureName = TEXT("NavigationTool");
	return FeatureName;
}

FName FNavigationToolExtender::GetToolInstanceId(const ISequencer& InSequencer)
{
	const USequencerSettings* const SequencerSettings = InSequencer.GetSequencerSettings();
	return SequencerSettings ? SequencerSettings->GetFName() : NAME_None;
}

FName FNavigationToolExtender::GetToolInstanceId(const INavigationTool& InTool)
{
	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		return GetToolInstanceId(*Sequencer);
	}
	return NAME_None;
}

TSharedPtr<INavigationTool> FNavigationToolExtender::FindNavigationTool(const TSharedRef<ISequencer>& InSequencer)
{
	const USequencerSettings* const SequencerSettings = InSequencer->GetSequencerSettings();
	const FName SettingsName = SequencerSettings ? SequencerSettings->GetFName() : NAME_None;

	FNavigationToolInstance* const ToolInstance = Get().ToolInstances.Find(SettingsName);
	if (!ToolInstance)
	{
		return nullptr;
	}

	return ToolInstance->Instance;
}

bool FNavigationToolExtender::RegisterToolProvider(const TSharedRef<ISequencer>& InSequencer
	, const TSharedRef<FNavigationToolProvider>& InProvider)
{
	const FName ToolId = GetToolInstanceId(*InSequencer);
	if (ToolId.IsNone())
	{
		UE_LOG(LogSequenceNavigator, Error, TEXT("Invalid tool instance name: %s")
			, *ToolId.ToString());
		return false;
	}

	const FName NewProviderId = InProvider->GetIdentifier();

	if (NewProviderId.IsNone())
	{
		UE_LOG(LogSequenceNavigator, Error, TEXT("Invalid provider name: %s")
			, *NewProviderId.ToString());
		return false;
	}

	if (const TSharedPtr<FNavigationToolProvider> ExistingProvider = FindToolProvider(ToolId, NewProviderId))
	{
		UE_LOG(LogSequenceNavigator, Warning, TEXT("Provider already registered: %s")
			, *NewProviderId.ToString());
		return true;
	}

	FNavigationToolExtender& This = Get();

	This.OnSequencerCreated(InSequencer);

	FNavigationToolInstance* const ToolInstance = This.ToolInstances.Find(ToolId);
	if (!ToolInstance)
	{
		UE_LOG(LogSequenceNavigator, Error, TEXT("Tool instance could not be created for provider: %s")
			, *NewProviderId.ToString());
		return true;
	}

	ToolInstance->Providers.Add(InProvider);

	AddSequencerToolBarExtension(*ToolInstance);

	UE_LOG(LogSequenceNavigator, Log, TEXT("Tool instance '%s' provider '%s' registered")
		, *ToolId.ToString(), *NewProviderId.ToString());

	This.ProvidersChangedDelegate.Broadcast(ToolId, InProvider, ENavigationToolProvidersChangeType::Add);

	return true;
}

bool FNavigationToolExtender::UnregisterToolProvider(const FName InToolId, const FName InProviderId)
{
	FNavigationToolExtender& This = Get();

	FNavigationToolInstance* const ToolInstance = This.ToolInstances.Find(InToolId);
	if (!ToolInstance)
	{
		return false;
	}

	bool bProviderRemoved = false;

	for (auto It = ToolInstance->Providers.CreateIterator(); It; ++It)
	{
		const TSharedRef<FNavigationToolProvider>& Provider = *It;
		if (Provider->GetIdentifier() == InProviderId)
		{
			UE_LOG(LogSequenceNavigator, Log, TEXT("Provider unregistered: %s")
				, *Provider->GetIdentifier().ToString());

			This.ProvidersChangedDelegate.Broadcast(InToolId, Provider, ENavigationToolProvidersChangeType::Remove);

			It.RemoveCurrent();
			bProviderRemoved = true;

			break;
		}
	}

	if (bProviderRemoved && ToolInstance->WeakSequencer.IsValid())
	{
		if (!AnyProviderSupportsSequencer(InToolId, *ToolInstance->WeakSequencer.Pin()))
		{
			RemoveSequencerToolBarExtension(*ToolInstance);
		}
	}

	return false;
}

TSet<TSharedRef<FNavigationToolProvider>>* FNavigationToolExtender::FindToolProviders(const FName InToolId)
{
	if (FNavigationToolInstance* const ToolInstance = Get().ToolInstances.Find(InToolId))
	{
		return &ToolInstance->Providers;
	}
	return nullptr;
}

TSharedPtr<FNavigationToolProvider> FNavigationToolExtender::FindToolProvider(const FName InToolId, const FName InProviderId)
{
	if (FNavigationToolInstance* const ToolInstance = Get().ToolInstances.Find(InToolId))
	{
		for (const TSharedRef<FNavigationToolProvider>& Provider : ToolInstance->Providers)
		{
			if (Provider->GetIdentifier() == InProviderId)
			{
				return Provider;
			}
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
	for (const TPair<FName, FNavigationToolInstance>& InstancePair : Get().ToolInstances)
	{
		for (const TSharedRef<FNavigationToolProvider>& Provider : InstancePair.Value.Providers)
		{
			// Stop processing if the function returns false
			if (!InPredicate(InstancePair.Key, Provider))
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

void FNavigationToolExtender::AddSequencerToolBarExtension(const FNavigationToolInstance& InToolInstance)
{
	if (!InToolInstance.Instance.IsValid() || !InToolInstance.WeakSequencer.IsValid())
	{
		return;
	}

	if (!FModuleManager::Get().IsModuleLoaded(TEXT("ToolMenus")))
	{
		return;
	}

	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return;
	}

	UToolMenu* const ToolMenu = ToolMenus->ExtendMenu(TEXT("Sequencer.MainToolBar"));
	if (!ToolMenu)
	{
		return;
	}

	FToolMenuSection& NavigationToolSection = ToolMenu->FindOrAddSection(TEXT("NavigationTool"));

	FToolMenuEntry ToggleTabVisibleEntry = FToolMenuEntry::InitToolBarButton(
		FNavigationToolCommands::Get().ToggleToolTabVisible,
		TAttribute<FText>(), TAttribute<FText>(),
		FSlateIcon(FNavigationToolStyle::Get().GetStyleSetName(), TEXT("Icon.ToolBar")));
	ToggleTabVisibleEntry.SetCommandList(InToolInstance.Instance->GetBaseCommandList());
	ToggleTabVisibleEntry.StyleNameOverride = TEXT("SequencerToolbar");
	NavigationToolSection.AddEntry(ToggleTabVisibleEntry);
}

void FNavigationToolExtender::RemoveSequencerToolBarExtension(const FNavigationToolInstance& InToolInstance)
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("ToolMenus")))
	{
		return;
	}

	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return;
	}

	if (UToolMenu* const ToolMenu = ToolMenus->FindMenu(TEXT("Sequencer.MainToolBar")))
	{
		ToolMenu->RemoveSection(TEXT("NavigationTool"));
	}
}

bool FNavigationToolExtender::AnyProviderSupportsSequencer(const FName InToolId, const ISequencer& InSequencer)
{
	UMovieSceneSequence* const Sequence = InSequencer.GetRootMovieSceneSequence();
	if (!Sequence)
	{
		return false;
	}

	bool bSupportsSequencer = false;

	ForEachToolProvider(InToolId, [Sequence, &bSupportsSequencer]
		(const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			if (InProvider->IsSequenceSupported(Sequence))
			{
				bSupportsSequencer = true;
				return false;
			}
			return true; // Continue processing providers
		});

	return bSupportsSequencer;
}

FSlateIcon FNavigationToolExtender::FindOverrideIcon(TSharedPtr<const FNavigationToolItem> InItem)
{
	if (const TSharedPtr<INavigationToolIconCustomization> CustomizationToUse = Get().GetCustomizationForItem(InItem))
	{
		return CustomizationToUse->GetOverrideIcon(InItem);
	}
	return FSlateIcon();
}

void FNavigationToolExtender::RegisterOverridenIcon_Internal(const FNavigationToolItemTypeId& InItemTypeId, const TSharedRef<INavigationToolIconCustomization>& InIconCustomization)
{
	FIconCustomizationKey Key;
	Key.ItemTypeId = InItemTypeId;
	Key.CustomizationSpecializationIdentifier = InIconCustomization->GetToolItemIdentifier();

	if (!IconRegistry.Contains(Key))
	{
		IconRegistry.Add(Key, InIconCustomization);
	}
}

void FNavigationToolExtender::UnregisterOverriddenIcon_Internal(const FNavigationToolItemTypeId& InItemTypeId, const FName& InSpecializationIdentifier)
{
	FIconCustomizationKey Key;
	Key.ItemTypeId = InItemTypeId;
	Key.CustomizationSpecializationIdentifier = InSpecializationIdentifier;

	IconRegistry.Remove(Key);
}

TSharedPtr<INavigationToolIconCustomization> FNavigationToolExtender::GetCustomizationForItem(const TSharedPtr<const FNavigationToolItem>& InItem) const
{
	if (!InItem.IsValid())
	{
		return nullptr;
	}

	// There is always going to be just one icon customization that supports the item since it checks specifically for the SupportCustomization
	for (const TPair<FIconCustomizationKey, TSharedPtr<INavigationToolIconCustomization>>& IconCustomization : IconRegistry)
	{
		if (IconCustomization.Key.ItemTypeId == InItem->GetTypeId()
			&& IconCustomization.Value->HasOverrideIcon(InItem))
		{
			return IconCustomization.Value;
		}
	}

	return nullptr;
}

} // namespace UE::SequenceNavigator
