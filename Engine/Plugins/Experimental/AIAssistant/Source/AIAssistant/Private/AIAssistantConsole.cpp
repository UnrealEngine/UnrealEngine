// Copyright Epic Games, Inc. All Rights Reserved.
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

	// Currently selected AI assistant profile.
	FAutoConsoleVariableRef ProfileConsoleVariableRef(
		*UefnModeConsoleVariableName, bIsUefnModeConsoleVariableValue,
		TEXT("Controls the currently selected AI assistant profile UE vs. UEFN."));

	// Selects the agent undo strategy (see EAgentUndoMode). Read each time the
	// staging backend is constructed (per assistant page load).
	bool bAgentUndoPerAgentStack = false;
	FAutoConsoleVariableRef CVarAgentUndoPerAgentStack(
		TEXT("ai.assistant.agent_undo.per_agent_undo_stack"),
		bAgentUndoPerAgentStack,
		TEXT("Read when the assistant's staging backend is created (assistant panel "
			 "initialization and each page reload) and fixed for that backend's lifetime: "
			 "set at startup or at runtime; a runtime change takes effect the next time "
			 "the assistant page loads, not mid-session. "
			 "When true, agent tool-call edits are captured in an isolated per-agent undo "
			 "buffer with reinstancing-safe records and a safe reject; they never enter the "
			 "editor's own undo queue. When false (default), agent edits are ordinary "
			 "transactions on the editor's global undo buffer so the user can Ctrl+Z them "
			 "(interleaved with their own edits) - the crash-exposed path: a user undo across a "
			 "step that a Blueprint reinstance poisoned can crash, the same ambient risk as "
			 "manual editing; the programmatic 'reject' is guarded (flush + detect + refuse)."));

	bool IsAgentUndoPerAgentStack()
	{
		return bAgentUndoPerAgentStack;
	}

	bool FUefnModeSubscription::bPreviousIsUefnModeConsoleVariableValue = bDefaultUefnMode;
	UE::FMutex FUefnModeSubscription::SubscriptionsLock;
	TDoubleLinkedList<FUefnModeSubscription*> FUefnModeSubscription::Subscriptions;

	FUefnModeSubscription::FUefnModeSubscription(TFunction<void(bool)>&& OnUefnModeFunction) :
		OnUefnMode(MoveTemp(OnUefnModeFunction))
	{
		{
			UE::TUniqueLock Lock(SubscriptionsLock);
			Subscriptions.AddHead(this);
		}
		InitializeUefnModeConsoleVariableSink();
		OnUefnMode(bIsUefnModeConsoleVariableValue);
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
		bPreviousIsUefnModeConsoleVariableValue = bIsUefnModeConsoleVariableValue;
	}

	void FUefnModeSubscription::NotifyUefnModeConsoleVariableUpdated()
	{
		UE::TUniqueLock Lock(SubscriptionsLock);
		bool bIsUefnMode = bIsUefnModeConsoleVariableValue;
		if (bPreviousIsUefnModeConsoleVariableValue != bIsUefnMode)
		{
			for (auto& Subscription : Subscriptions)
			{
				Subscription->OnUefnMode(bIsUefnModeConsoleVariableValue);
			}
			bPreviousIsUefnModeConsoleVariableValue = bIsUefnMode;
		}
	}
}