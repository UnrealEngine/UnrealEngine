// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AIAssistantConsole.h"

#include "Async/UniqueLock.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AIAssistant
{
	constexpr bool bDefaultUefnMode = false;

	// IMPORTANT: Do not rename this without ensuring all references in Fortnite are updated.
	const FString UefnModeConsoleVariableName(TEXT("ai.assistant.uefn"));

	bool bIsUefnModeConsoleVariableValue = bDefaultUefnMode;

	// ReadOnly stops a plain console assignment. The setcvar command skips the ReadOnly check and
	// assigns at Console priority, or at the priority its -setby argument names. This callback
	// unsets any priority above Code, so the variable falls back to the value the host set.
	//
	// Registration records no Code entry in the variable's history, while a configuration value
	// that registration rejects still enters it. Without a host, the unset would fall back to that
	// value, so the callback sets the default at Code instead.
	static void UnsetHostModeOverride(IConsoleVariable* HostMode)
	{
		const EConsoleVariableFlags SetBy = EConsoleVariableFlags(HostMode->GetFlags() & ECVF_SetByMask);
		if (SetBy > ECVF_SetByCode)
		{
			HostMode->Unset(SetBy);
			if ((HostMode->GetFlags() & ECVF_SetByMask) < ECVF_SetByCode)
			{
				HostMode->Set(bDefaultUefnMode, ECVF_SetByCode);
			}
		}
	}

	// Code priority prevents configuration loaded before registration from overriding the host.
	FAutoConsoleVariableRef HostModeConsoleVariableRef(
		*UefnModeConsoleVariableName, bIsUefnModeConsoleVariableValue,
		TEXT("Reports the editor host mode: false for UE, true for UEFN."),
		FConsoleVariableDelegate::CreateStatic(&UnsetHostModeOverride),
		ECVF_ReadOnly | ECVF_SetByCode);

	UE::FMutex FUefnModeSubscription::SubscriptionsLock;
	TDoubleLinkedList<FUefnModeSubscription*> FUefnModeSubscription::Subscriptions;

	FUefnModeSubscription::FUefnModeSubscription(TFunction<void(bool)>&& OnUefnModeFunction) :
		OnUefnMode(MoveTemp(OnUefnModeFunction))
	{
		InitializeUefnModeConsoleVariableSink();
		bool bIsUefnMode = bDefaultUefnMode;
		{
			UE::TUniqueLock Lock(SubscriptionsLock);
			bIsUefnMode = bIsUefnModeConsoleVariableValue;
			bLastNotifiedUefnMode = bIsUefnMode;
			Subscriptions.AddHead(this);
		}
		OnUefnMode(bIsUefnMode);
	}

	FUefnModeSubscription::~FUefnModeSubscription()
	{
		UE::TUniqueLock Lock(SubscriptionsLock);
		Subscriptions.RemoveNode(this);
	}

	void FUefnModeSubscription::InitializeUefnModeConsoleVariableSink()
	{
		static FAutoConsoleVariableSink SubscriptionSink(
			FConsoleCommandDelegate::CreateStatic(NotifyUefnModeConsoleVariableUpdated));
		(void)SubscriptionSink;
	}

	void FUefnModeSubscription::NotifyUefnModeConsoleVariableUpdated()
	{
		// Each subscription is compared with the mode it was last given. A subscription created
		// while a change is pending already has the new mode, and the mode can change back before
		// the sink runs, so no single shared value describes every subscription.
		UE::TUniqueLock Lock(SubscriptionsLock);
		const bool bIsUefnMode = bIsUefnModeConsoleVariableValue;
		for (FUefnModeSubscription* Subscription : Subscriptions)
		{
			if (Subscription->bLastNotifiedUefnMode != bIsUefnMode)
			{
				Subscription->bLastNotifiedUefnMode = bIsUefnMode;
				Subscription->OnUefnMode(bIsUefnMode);
			}
		}
	}

	// IMPORTANT: Do not rename this without ensuring all references in Fortnite are updated.
	const FString ProjectIdConsoleVariableName(TEXT("ai.assistant.project_id"));

	FString ProjectIdConsoleVariableValue;

	FAutoConsoleVariableRef ProjectIdConsoleVariableRef(
		*ProjectIdConsoleVariableName, ProjectIdConsoleVariableValue,
		TEXT("Identifier of the project the editor currently has open. Published by the host - "
			"UEFN sets it to the id of the open island - and forwarded to the assistant on the "
			"agent environment descriptor. Empty when the host has no project open."));

	FString GetHostProjectId()
	{
		return ProjectIdConsoleVariableValue;
	}

	FString FProjectIdSubscription::PreviousProjectIdConsoleVariableValue;
	UE::FMutex FProjectIdSubscription::SubscriptionsLock;
	TDoubleLinkedList<FProjectIdSubscription*> FProjectIdSubscription::Subscriptions;

	FProjectIdSubscription::FProjectIdSubscription(TFunction<void()>&& OnProjectIdChangedFunction) :
		OnProjectIdChanged(MoveTemp(OnProjectIdChangedFunction))
	{
		{
			UE::TUniqueLock Lock(SubscriptionsLock);
			Subscriptions.AddHead(this);
		}
		InitializeProjectIdConsoleVariableSink();
	}

	FProjectIdSubscription::~FProjectIdSubscription()
	{
		UE::TUniqueLock Lock(SubscriptionsLock);
		Subscriptions.RemoveNode(this);
	}

	void FProjectIdSubscription::InitializeProjectIdConsoleVariableSink()
	{
		static FAutoConsoleVariableSink SubscriptionSink(
			FConsoleCommandDelegate::CreateStatic(NotifyProjectIdConsoleVariableUpdated));

		// The sink fires for any console variable change, so the last seen value has to be
		// baselined or the first unrelated change would look like a project switch. Baseline
		// once rather than per construction: re-baselining would let a second subscriber
		// swallow a change the first has not been notified of yet.
		UE::TUniqueLock Lock(SubscriptionsLock);
		static bool bBaselined = false;
		if (!bBaselined)
		{
			PreviousProjectIdConsoleVariableValue = ProjectIdConsoleVariableValue;
			bBaselined = true;
		}
	}

	void FProjectIdSubscription::NotifyProjectIdConsoleVariableUpdated()
	{
		UE::TUniqueLock Lock(SubscriptionsLock);
		if (PreviousProjectIdConsoleVariableValue == ProjectIdConsoleVariableValue)
		{
			return;
		}

		PreviousProjectIdConsoleVariableValue = ProjectIdConsoleVariableValue;
		for (FProjectIdSubscription* Subscription : Subscriptions)
		{
			Subscription->OnProjectIdChanged();
		}
	}
}
