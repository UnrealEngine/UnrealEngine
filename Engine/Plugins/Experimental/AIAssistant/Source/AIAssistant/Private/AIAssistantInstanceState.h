// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class UAIAssistantInstance;
class UToolCallAsyncResultString;

namespace UE::AIAssistant
{
	struct FConversationUpdateEvent;
	class FSendAndReplySession;
	class FWebApplication;

	struct FSendTextMessageReply : public FJsonSerializable
	{
		FString ConversationId;
		FString Reply;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("conversationId", ConversationId);
			JSON_SERIALIZE("reply", Reply);
		END_JSON_SERIALIZER
	};

	/**
	 * Internal state for UAIAssistantInstance. Tracks in-flight reply sessions
	 * and forwards FWebApplication::OnConversationUpdated events to the owning
	 * UAIAssistantInstance's BlueprintAssignable multicast.
	 */
	class FAIAssistantInstanceState : public TSharedFromThis<FAIAssistantInstanceState>
	{
	public:
		/**
		 * @param InOwner UAIAssistantInstance whose OnConversationUpdated
		 *        delegate should mirror events from the bound WebApplication.
		 *        May be nullptr; can be repointed later via SetOwner.
		 */
		explicit FAIAssistantInstanceState(UAIAssistantInstance* InOwner);

		/**
		 * Resolves every in-flight FSendAndReplySession with a shutdown error.
		 * Safe to invoke even if InFlightSessions is empty.
		 */
		~FAIAssistantInstanceState();

		FAIAssistantInstanceState(const FAIAssistantInstanceState&) = delete;
		FAIAssistantInstanceState& operator=(const FAIAssistantInstanceState&) = delete;
		FAIAssistantInstanceState(FAIAssistantInstanceState&&) = delete;
		FAIAssistantInstanceState& operator=(FAIAssistantInstanceState&&) = delete;

		/**
		 * Bind the forwarding lambda to InWebApplication.OnConversationUpdated.
		 * May be called multiple times across rebinds to distinct WebApplications;
		 * each call adds a new subscription that lives as long as its target
		 * WebApplication. Must be called after the object is held by a TSharedPtr
		 * (i.e. post-MakeShared).
		 */
		void Subscribe(FWebApplication& InWebApplication);

		/**
		 * Resolve every in-flight FSendAndReplySession with a shutdown error.
		 * Called when the bound WebApplication signals OnShutdown, when the
		 * state is rebound to a different WebApplication, and from the
		 * destructor; safe to invoke when InFlightSessions is empty or has
		 * already been drained.
		 */
		void HandleWebApplicationShutdown();

		/**
		 * Send a user message. Returned async result resolves with the canonical
		 * conversation ID the message was bound to, or with an error string on
		 * failure.
		 *
		 * @param InConversationId Existing conversation ID; empty to start a new one.
		 * @param Message Visible prompt text.
		 * @param HiddenContext Additional context not displayed to the user.
		 */
		TStrongObjectPtr<UToolCallAsyncResultString> SendTextMessage(
			const FString& InConversationId,
			const FString& Message,
			const FString& HiddenContext);

		/**
		 * Send a user message and resolve with the assistant's reply text once
		 * generation completes. Tool-call rounds are transparent. Resolves with
		 * an error if generation is stopped or the WebApplication shuts down
		 * before the reply arrives.
		 *
		 * @param InConversationId Existing conversation ID; empty to start a new one.
		 * @param Message Visible prompt text.
		 * @param HiddenContext Additional context not displayed to the user.
		 */
		TStrongObjectPtr<UToolCallAsyncResultString> SendTextMessageAndGetReply(
			const FString& InConversationId,
			const FString& Message,
			const FString& HiddenContext);

		/**
		 * Fetch a conversation serialized as raw JSON. Empty InConversationId
		 * resolves to the active conversation.

		 * @param InConversationId Existing conversation ID.
		 */
		TStrongObjectPtr<UToolCallAsyncResultString> GetConversationJson(
			const FString& InConversationId);

		/**
		 * Repoint the owner. Used by tests that construct the state with a
		 * null owner and attach the listener afterward.
		 */
		void SetOwner(UAIAssistantInstance* InOwner);

	private:
		/**
		 * Multicast subscription entry point. Forwards the event to every
		 * in-flight session via Session->HandleUpdate, then broadcasts the
		 * translated (ConversationId, UpdateType) pair on the Owner's
		 * delegate.
		 */
		void OnConversationUpdated(
			FWebApplication& InWebApplication, const FConversationUpdateEvent& Event);

		/**
		 * Erase Session from InFlightSessions. Called by FSendAndReplySession
		 * when it resolves (success or non-shutdown error). The shutdown drain
		 * path moves InFlightSessions out first, so reentry from CancelWithShutdown
		 * is a no-op.
		 */
		void OnSessionFinished(FSendAndReplySession& Session);

		TWeakObjectPtr<UAIAssistantInstance> Owner;
		TWeakPtr<FWebApplication> CurrentWebApplication;
		// Owns sessions; HandleWebApplicationShutdown drains them with a shutdown error.
		TArray<TSharedRef<FSendAndReplySession>> InFlightSessions;

		friend class FSendAndReplySession;
	};
}
