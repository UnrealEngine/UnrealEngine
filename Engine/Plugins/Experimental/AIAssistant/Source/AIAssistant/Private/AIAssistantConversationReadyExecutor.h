// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Async/Mutex.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantExecuteWhenReady.h"

namespace UE::AIAssistant
{
	// Handles enqueuing of operations against a conversation until it's ready to accept messages.
	class FConversationReadyExecutor : public FExecuteWhenReady
	{
	public:
		using FGetExecuteWhenReadyStateFunc = TFunction<FExecuteWhenReady::EExecuteWhenReadyState()>;

		// Conversation a queued operation acts on. Starting a conversation replaces the
		// selected one, so operations on it are superseded; operations addressed to a
		// conversation by ID stay queued until the executor is ready.
		enum class EConversationTarget : uint8
		{
			Selected,
			Addressed
		};

	public:
		// Construct with a delegate that retrieves additional execution when ready state.
		AIASSISTANT_API FConversationReadyExecutor(
			FGetExecuteWhenReadyStateFunc&& GetExecuteWhenReadyStateDelegate =
				FGetExecuteWhenReadyStateFunc());

		virtual ~FConversationReadyExecutor() = default;

		// Reset to the initial state.
		AIASSISTANT_API void Reset();

		// Notify the executor that the agent environment has been configured.
		AIASSISTANT_API void NotifyAgentEnvironmentConfigured();

		// Notify the executor that the agent environment is being reconfigured.
		AIASSISTANT_API void NotifyAgentEnvironmentReconfiguring();

		// Whether the agent environment has been configured.
		bool IsAgentEnvironmentConfigured() const { return bConfiguredAgentEnvironment; }

		// Set the creating conversation flag returning the previous value.
		AIASSISTANT_API bool SetCreatingConversation(bool bNewCreatingConversation);

		/**
		 * End conversation creation after it failed. Every queued operation is cancelled
		 * rather than run, and operations queued afterwards run as soon as the executor is
		 * ready.
		 */
		AIASSISTANT_API void FailConversationCreation();

		/**
		 * Number of times conversation creation has started or finished. An operation that
		 * reads a different value when it runs than when it was queued waited while a
		 * conversation was being created.
		 * @return Count of changes to the creating conversation flag.
		 */
		AIASSISTANT_API uint32 GetConversationCreationGeneration() const;

		/**
		 * Run Callable once the executor is ready, or now if it already is.
		 * @param Callable Receives Execute when run, Superseded when a new conversation (or a
		 *                 later Selected operation queued during its creation) replaced it,
		 *                 and Cancel when the executor was reset or rejected the operation.
		 * @param Target Conversation the operation acts on. Selected operations are superseded
		 *               when a conversation starts; Addressed ones stay queued until
		 *               conversation creation finishes.
		 */
		template<class CallableType>
		void ExecuteWhenReady(
			CallableType&& Callable, EConversationTarget Target = EConversationTarget::Selected)
		{
			SupersedeSelectedOperationsIfCreatingConversation(Target);
			FExecuteWhenReady::ExecuteWhenReady(Forward<CallableType>(Callable), GroupOf(Target));
		}

	protected:
		AIASSISTANT_API FExecuteWhenReady::EExecuteWhenReadyState GetExecuteWhenReadyState() override;

	private:
		AIASSISTANT_API void SupersedeSelectedOperationsIfCreatingConversation(
			EConversationTarget Target);

		static constexpr int32 GroupOf(EConversationTarget Target)
		{
			return static_cast<int32>(Target);
		}
		// A callable queued through the base class without a group acts on the selected
		// conversation.
		static_assert(
			static_cast<int32>(EConversationTarget::Selected) == FExecuteWhenReady::DefaultGroup);

	private:
		mutable UE::FMutex StateMutex;
		bool bConfiguredAgentEnvironment;
		bool bCreatingConversation = false;
		uint32 ConversationCreationGeneration = 0;
		FGetExecuteWhenReadyStateFunc GetExecuteWhenReadyStateDelegate;

	};
}
