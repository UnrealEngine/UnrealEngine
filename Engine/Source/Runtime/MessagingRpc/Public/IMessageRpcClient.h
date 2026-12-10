// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MessageEndpoint.h"
#include "Misc/Guid.h"
#include "IMessageContext.h"
#include "IMessageRpcCall.h"
#include "Async/IAsyncProgress.h"
#include "Async/IAsyncTask.h"
#include "Async/Future.h"
#include "Async/AsyncResult.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"

#include <atomic>

/**
 * Interface for RPC clients.
 *
 * Clients must be owned by a shared pointer (IMessagingRpcModule::CreateRpcClient returns one): a call refers back to
 * its client weakly, so that cancelling it after the client is gone does nothing.
 *
 * Calls may be made from any thread, but a call's OnProgressChanged delegate is unguarded and runs on the client's
 * recipient thread (the thread that created it): bind it on that thread.
 */
class IMessageRpcClient
	: public TSharedFromThis<IMessageRpcClient>
{
	/** Abstract base class for RPC calls. */
	class FCall
		: public IAsyncProgress
		, public IAsyncTask
		, public IMessageRpcCall
	{
	public:

		// LastUpdated starts at creation, so the client's first resend comes a full retry interval after the call.
		FCall()
			: LastUpdated(FDateTime::UtcNow())
			, State(EAsyncTaskState::Running)
			, TimeCreated(LastUpdated)
		{ }

	public:

		FSimpleDelegate& OnCancelled()
		{
			return CanceledDelegate;
		}

	public:

		virtual TOptional<float> GetCompletion() override
		{
			FScopeLock Lock(&ProgressLock);
			return Completion;
		}

		virtual FText GetStatusText() override
		{
			FScopeLock Lock(&ProgressLock);
			return StatusText;
		}

		virtual FSimpleDelegate& OnProgressChanged() override
		{
			return ProgressChangedDelegate;
		}

	public:

		virtual void Cancel() override
		{
			// A finished call has nothing left to cancel, and must not reach a client that has failed it on the way out.
			// Otherwise it is marked cancelled before the delegate runs: the delegate completes the call (see
			// FMessageRpcClient::CancelCall), and anything that sees the future become ready must already see the call
			// as cancelled. TimeOut leaves this state alone.
			EAsyncTaskState Expected = EAsyncTaskState::Running;
			if (!State.compare_exchange_strong(Expected, EAsyncTaskState::Cancelled))
			{
				return;
			}
			CanceledDelegate.ExecuteIfBound();
		}

		virtual EAsyncTaskState GetTaskState() override
		{
			return State;
		}

	public:

		virtual FDateTime GetLastUpdated() const override
		{
			FScopeLock Lock(&ProgressLock);
			return LastUpdated;
		}

		virtual FDateTime GetTimeCreated() const override
		{
			return TimeCreated;
		}

		virtual void UpdateProgress(float InCompletion, const FText& InStatusText) override
		{
			{
				FScopeLock Lock(&ProgressLock);
				Completion = InCompletion;
				StatusText = InStatusText;
				LastUpdated = FDateTime::UtcNow();
			}

			// Outside the lock: the delegate may read the progress back, or call into the client.
			ProgressChangedDelegate.ExecuteIfBound();
		}

	protected:

		/**
		 * Guards Completion, StatusText and LastUpdated: the client updates them on its recipient thread, while the
		 * caller may read them on any thread. Nothing is called while it is held.
		 */
		mutable FCriticalSection ProgressLock;

		float Completion;
		FDateTime LastUpdated;
		/** Atomic because the caller may cancel while the client completes or times out the call on another thread. */
		std::atomic<EAsyncTaskState> State;
		FText StatusText;
		FDateTime TimeCreated;

	private:

		FSimpleDelegate CanceledDelegate;
		FSimpleDelegate ProgressChangedDelegate;
	};


	/** Template for RPC requests. */
	template<typename RpcType, typename... P>
	class TCall
		: public FCall
	{
	public:

		TCall(const FGuid& CallId, P... Params)
			: MessageTemplate(new typename RpcType::FRequest(Params...))
		{
			MessageTemplate->CallId = CallId;
		}

		virtual ~TCall()
		{
			delete MessageTemplate;
		}

		virtual void Complete(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& ResponseContext) override
		{
			const bool bSucceeded = ResponseContext->GetMessageTypeInfo() == RpcType::FResponse::StaticStruct();

			// Cancel may have won the race with this reply after the reply took the call out of the client's table,
			// leaving CancelCall nothing to complete. The call then stays cancelled and resolves to the default result,
			// as CancelCall would have done.
			EAsyncTaskState Expected = EAsyncTaskState::Running;
			if (State.compare_exchange_strong(Expected, bSucceeded ? EAsyncTaskState::Completed : EAsyncTaskState::Failed) && bSucceeded)
			{
				Promise.SetValue(static_cast<const typename RpcType::FResponse*>(ResponseContext->GetMessage())->Result);
			}
			else
			{
				Promise.SetValue(typename RpcType::FResult());
			}
		}

		virtual void* ConstructMessage() const override
		{
			return FMessageEndpoint::MakeMessage<typename RpcType::FRequest>(*MessageTemplate);
		}

		TFuture<typename RpcType::FResult> GetFuture()
		{
			return Promise.GetFuture();
		}

		virtual const FGuid& GetId() const override
		{
			return MessageTemplate->CallId;
		}

		virtual void* GetMessageTemplate() const override
		{
			return MessageTemplate;
		}

		virtual UScriptStruct* GetMessageType() const override
		{
			return RpcType::FRequest::StaticStruct();
		}

		virtual void TimeOut() override
		{
			// A cancelled call is completed through here too (FMessageRpcClient::CancelCall); keep it reported as cancelled.
			EAsyncTaskState Expected = EAsyncTaskState::Running;
			State.compare_exchange_strong(Expected, EAsyncTaskState::Failed);
			Promise.SetValue(typename RpcType::FResult());
		}

	private:

		TPromise<typename RpcType::FResult> Promise;
		typename RpcType::FRequest* MessageTemplate;
	};

public:

	/**
	 * Connect this client to an RPC server.
	 *
	 * @param InServerAddress The RPC server's message address.
	 * @see Disconnect
	 */
	virtual void Connect(const FMessageAddress& InServerAddress) = 0;

	/**
	 * Disconnect this client from the RPC server.
	 *
	 * @see Connect
	 */
	virtual void Disconnect() = 0;

	/**
	 * Whether the MessageRpcClient is currently connected to an RPC server.
	 *
	 * @return true if the client is connected, false otherwise.
	 */
	virtual bool IsConnected() const = 0;

public:

	/**
	 * Call a remote procedure.
	 *
	 * @param RpcType The RPC type definition.
	 * @param P The call parameter types.
	 * @param Params The call parameter list.
	 */
	template<typename RpcType, typename... P>
	TAsyncResult<typename RpcType::FResult> Call(P... Params)
	{
		typedef TCall<RpcType, P...> CallType;

		FGuid CallId = FGuid::NewGuid();
		TSharedRef<CallType> Call = MakeShareable(new CallType(CallId, Params...));
		{
			AddCall(Call);

			// A client being destroyed has no shared instance left. For reentrant calls
			// (a call that adds another call in it's continuation) this could crash when 
			// asking for a weak pointer. In that case there is nothing to cancel.
			if (DoesSharedInstanceExist())
			{
				Call->OnCancelled().BindLambda([WeakClient = AsWeak(), CallId]()
				{
					// Make sure the client still exist
					if (TSharedPtr<IMessageRpcClient> Client = WeakClient.Pin())
					{
						Client->CancelCall(CallId);
					}
				});
			}
		}

		return TAsyncResult<typename RpcType::FResult>(Call->GetFuture(), Call, Call);
	}

protected:

	/**
	 * Add an RPC request.
	 *
	 * @param Request The call to add.
	 */
	virtual void AddCall(const TSharedRef<IMessageRpcCall>& Call) = 0;

	/**
	 * Cancel the specified RPC call.
	 *
	 * @param CallId The unique identifier of the call to cancel.
	 */
	virtual void CancelCall(const FGuid& CallId) = 0;

public:

	/** Virtual destructor. */
	virtual ~IMessageRpcClient() = default;
};


Expose_TNameOf(IMessageRpcClient)
