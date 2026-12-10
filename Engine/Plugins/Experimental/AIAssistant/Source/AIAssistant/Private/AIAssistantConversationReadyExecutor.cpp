// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantConversationReadyExecutor.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AIAssistant
{
	FConversationReadyExecutor::FConversationReadyExecutor(
		FGetExecuteWhenReadyStateFunc&& GetExecuteWhenReadyStateFunc) :
			GetExecuteWhenReadyStateDelegate(MoveTemp(GetExecuteWhenReadyStateFunc))
	{
		Reset();
	}

	void FConversationReadyExecutor::Reset()
	{
		{
			UE::TUniqueLock Lock(StateMutex);
			bConfiguredAgentEnvironment = false;
			if (bCreatingConversation)
			{
				bCreatingConversation = false;
				++ConversationCreationGeneration;
			}
		}
		ResetExecuteWhenReady();
	}

	void FConversationReadyExecutor::NotifyAgentEnvironmentConfigured()
	{
		{
			UE::TUniqueLock Lock(StateMutex);
			bConfiguredAgentEnvironment = true;
		}
		UpdateExecuteWhenReady();
	}

	void FConversationReadyExecutor::NotifyAgentEnvironmentReconfiguring()
	{
		{
			UE::TUniqueLock Lock(StateMutex);
			bConfiguredAgentEnvironment = false;
		}
	}

	bool FConversationReadyExecutor::SetCreatingConversation(bool bNewCreatingConversation)
	{
		bool bPreviousCreatingConversation;
		bool bCreatingNewConversation;
		bool bCreatedNewConversation;
		{
			UE::TUniqueLock Lock(StateMutex);
			bPreviousCreatingConversation = bCreatingConversation;
			bCreatingConversation = bNewCreatingConversation;
			bCreatingNewConversation = !bPreviousCreatingConversation && bCreatingConversation;
			bCreatedNewConversation = bPreviousCreatingConversation && !bCreatingConversation;
			if (bCreatingNewConversation || bCreatedNewConversation)
			{
				++ConversationCreationGeneration;
			}
		}
		if (bCreatingNewConversation)
		{
			SupersedeExecuteWhenReady(GroupOf(EConversationTarget::Selected));
		}
		if (bCreatedNewConversation)
		{
			UpdateExecuteWhenReady();
		}
		return bPreviousCreatingConversation;
	}

	void FConversationReadyExecutor::FailConversationCreation()
	{
		{
			UE::TUniqueLock Lock(StateMutex);
			if (bCreatingConversation)
			{
				bCreatingConversation = false;
				++ConversationCreationGeneration;
			}
		}
		ResetExecuteWhenReady();
	}

	uint32 FConversationReadyExecutor::GetConversationCreationGeneration() const
	{
		UE::TUniqueLock Lock(StateMutex);
		return ConversationCreationGeneration;
	}

	FExecuteWhenReady::EExecuteWhenReadyState FConversationReadyExecutor::GetExecuteWhenReadyState()
	{
		if (GetExecuteWhenReadyStateDelegate)
		{
			auto ExecuteWhenReadyState = GetExecuteWhenReadyStateDelegate();
			if (ExecuteWhenReadyState != EExecuteWhenReadyState::Execute)
			{
				return ExecuteWhenReadyState;
			}
		}
		UE::TUniqueLock Lock(StateMutex);
		return !bConfiguredAgentEnvironment || bCreatingConversation
			? EExecuteWhenReadyState::Wait
			: EExecuteWhenReadyState::Execute;
	}

	void FConversationReadyExecutor::SupersedeSelectedOperationsIfCreatingConversation(
		EConversationTarget Target)
	{
		if (Target == EConversationTarget::Addressed)
		{
			return;
		}
		bool bShouldSupersede;
		{
			UE::TUniqueLock Lock(StateMutex);
			bShouldSupersede = bCreatingConversation;
		}
		// SupersedeExecuteWhenReady invokes each superseded callable; release StateMutex
		// first so they may re-enter the executor.
		if (bShouldSupersede)
		{
			SupersedeExecuteWhenReady(GroupOf(EConversationTarget::Selected));
		}
	}
}