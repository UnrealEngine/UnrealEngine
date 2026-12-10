// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Tests/MessageRpcTestMessages.h"

#include "Async/Async.h"
#include "Async/AsyncResult.h"
#include "Async/Future.h"
#include "Async/IAsyncTask.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IMessageBus.h"
#include "IMessageContext.h"
#include "IMessageRpcClient.h"
#include "IMessageRpcServer.h"
#include "IMessagingModule.h"
#include "IMessagingRpcModule.h"
#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "MessageRpcDefines.h"
#include "MessageRpcMessages.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"

#include <atomic>

/*
 * Tests for MessagingRpc, run on a private in-process message bus so no other endpoint sees their traffic.
 *
 *   Server    -- a raw endpoint (FProbe) plays the client and drives FMessageRpcServer at the protocol level, seeing
 *                every reply and progress message.
 *   Client    -- FProbe plays the server, so the client's resend, timeout and disconnect behaviour can be observed.
 *   EndToEnd  -- a real client against a real server.
 *
 * Endpoints are created on the game thread, so messages are delivered there as task-graph tasks, and the server
 * and client do their resends, timeouts and replies from the core ticker. The tests are therefore latent: they
 * poll on the core ticker while the engine keeps ticking. Timings use the real MessagingRpc constants
 * (MessageRpcDefines.h), so the resend and timeout tests take a few seconds each.
 */

namespace UE::MessagingRpc::Tests
{

/** Registered with the test server. Counts invocations; Echo answers with the request value unless EchoBehavior is set. */
struct FTestHandler
{
	std::atomic<int32> NumEchoCalls = 0;
	std::atomic<int32> NumOtherCalls = 0;
	TFunction<TAsyncResult<int32>(const FMessageRpcTestEchoRequest&)> EchoBehavior;

	TAsyncResult<int32> HandleEcho(const FMessageRpcTestEchoRequest& Request)
	{
		++NumEchoCalls;
		return EchoBehavior ? EchoBehavior(Request) : TAsyncResult<int32>(Request.Value);
	}

	TAsyncResult<bool> HandleOther(const FMessageRpcTestOtherRequest& /*Request*/)
	{
		++NumOtherCalls;
		return TAsyncResult<bool>(true);
	}
};

/** Task half of a deferred handler result; records whether the server cancelled it. */
class FTestTask : public IAsyncTask
{
public:
	std::atomic<bool> bCancelled = false;

	virtual void Cancel() override
	{
		bCancelled = true;
	}

	virtual EAsyncTaskState GetTaskState() override
	{
		return bCancelled ? EAsyncTaskState::Cancelled : EAsyncTaskState::Running;
	}
};

/** A handler result the test completes later, to keep a call pending on the server. */
class FDeferredResult
{
public:
	~FDeferredResult()
	{
		// An unfulfilled promise asserts when destroyed.
		Complete(0);
	}

	/** The result for the handler to return. Only the first call gets the deferred one. */
	TAsyncResult<int32> Take()
	{
		if (bTaken)
		{
			return TAsyncResult<int32>(-1);
		}
		bTaken = true;
		return TAsyncResult<int32>(Promise.GetFuture(), nullptr, Task);
	}

	void Complete(int32 Value)
	{
		if (!bCompleted)
		{
			bCompleted = true;
			Promise.SetValue(Value);
		}
	}

	bool WasCancelled() const
	{
		return Task->bCancelled;
	}

private:
	TPromise<int32> Promise;
	TSharedRef<FTestTask, ESPMode::ThreadSafe> Task = MakeShared<FTestTask>();
	bool bTaken = false;
	bool bCompleted = false;
};

/** A raw endpoint standing in for the other side of the RPC. Records everything it receives. */
class FProbe
{
public:
	struct FReceived
	{
		const UScriptStruct* Type = nullptr;
		FGuid CallId;
		/** The value of an echo request, or the result of an echo response. */
		int32 Value = 0;
		FMessageAddress Sender;
	};

	explicit FProbe(const TSharedRef<IMessageBus, ESPMode::ThreadSafe>& Bus)
	{
		Endpoint = FMessageEndpoint::Builder(TEXT("MessageRpcSpecProbe"), Bus)
			.WithCatchall(this, &FProbe::HandleMessage);
	}

	FMessageAddress GetAddress() const
	{
		return Endpoint->GetAddress();
	}

	template<typename MessageType>
	void Send(MessageType* Message, const FMessageAddress& Recipient)
	{
		Endpoint->Send(Message, Recipient);
	}

	/** Messages of Type received so far, for CallId, or for any call when CallId is invalid. */
	TArray<FReceived> Received(const UScriptStruct* Type, const FGuid& CallId = FGuid()) const
	{
		FScopeLock Lock(&MessagesLock);
		return Messages.FilterByPredicate([Type, &CallId](const FReceived& Entry)
		{
			return Entry.Type == Type && (!CallId.IsValid() || Entry.CallId == CallId);
		});
	}

	int32 Num(const UScriptStruct* Type, const FGuid& CallId = FGuid()) const
	{
		return Received(Type, CallId).Num();
	}

	/** When set, echo requests are answered with their value, as a server would. */
	bool bAnswerEcho = false;

private:
	void HandleMessage(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
	{
		const UScriptStruct* Type = Context->GetMessageTypeInfo().Get();
		if (!Type)
		{
			return;
		}

		FReceived Entry;
		Entry.Type = Type;
		Entry.Sender = Context->GetSender();

		const void* Message = Context->GetMessage();
		if (Type == FMessageRpcProgress::StaticStruct())
		{
			Entry.CallId = static_cast<const FMessageRpcProgress*>(Message)->CallId;
		}
		else if (Type == FMessageRpcUnhandled::StaticStruct())
		{
			Entry.CallId = static_cast<const FMessageRpcUnhandled*>(Message)->CallId;
		}
		else if (Type == FMessageRpcCancel::StaticStruct())
		{
			Entry.CallId = static_cast<const FMessageRpcCancel*>(Message)->CallId;
		}
		else if (Type->IsChildOf(FRpcMessage::StaticStruct()))
		{
			Entry.CallId = static_cast<const FRpcMessage*>(Message)->CallId;
		}

		if (Type == FMessageRpcTestEchoRequest::StaticStruct())
		{
			Entry.Value = static_cast<const FMessageRpcTestEchoRequest*>(Message)->Value;
		}
		else if (Type == FMessageRpcTestEchoResponse::StaticStruct())
		{
			Entry.Value = static_cast<const FMessageRpcTestEchoResponse*>(Message)->Result;
		}

		{
			FScopeLock Lock(&MessagesLock);
			Messages.Add(Entry);
		}

		if (bAnswerEcho && Type == FMessageRpcTestEchoRequest::StaticStruct())
		{
			FMessageRpcTestEchoResponse* Response = FMessageEndpoint::MakeMessage<FMessageRpcTestEchoResponse>(Entry.Value);
			Response->CallId = Entry.CallId;
			Endpoint->Send(Response, Entry.Sender);
		}
	}

	mutable FCriticalSection MessagesLock;
	TArray<FReceived> Messages;
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;
};

} // namespace UE::MessagingRpc::Tests


BEGIN_DEFINE_SPEC(FMessageRpcSpec, "MessagingRpc",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	TSharedPtr<IMessageBus, ESPMode::ThreadSafe> Bus;
	TSharedPtr<UE::MessagingRpc::Tests::FTestHandler> Handler;
	TSharedPtr<IMessageRpcServer> Server;
	TSharedPtr<IMessageRpcClient> Client;
	TUniquePtr<UE::MessagingRpc::Tests::FProbe> Probe;

	void CreateBus();
	void CreateServer();
	void CreateClient(const FMessageAddress& ServerAddress);
	void TearDown();

	/** Probe -> server: an echo request with an explicit CallId, so a test can match replies and cancel it. */
	void SendEcho(const FGuid& CallId, int32 Value);
	/** Probe -> server: a cancel for CallId. */
	void SendCancel(const FGuid& CallId);

	/** Polls Predicate every frame; runs Then with whether it held, once it holds or TimeoutSeconds pass. */
	void WaitUntil(TFunction<bool()> Predicate, double TimeoutSeconds, TFunction<void(bool)> Then);
	/** Runs Then after Seconds. */
	void WaitFor(double Seconds, TFunction<void()> Then);

	/**
	 * Tickers registered by WaitUntil. TearDown removes any still pending: when a latent test hits its own timeout,
	 * the fixture is torn down while a wait may still be registered, and that wait would otherwise run against
	 * destroyed objects and a finished test.
	 */
	TArray<FTSTicker::FDelegateHandle> WaitTickers;

	/**
	 * Worker tasks started by a test, each holding its own client reference. TearDown waits for them before it destroys
	 * the client, so the client is never destroyed on a pool thread, even when a latent test timed out first.
	 */
	TArray<TFuture<void>> Workers;

END_DEFINE_SPEC(FMessageRpcSpec)


void FMessageRpcSpec::CreateBus()
{
	Bus = IMessagingModule::Get().CreateBus(TEXT("MessageRpcSpec"));
	Probe = MakeUnique<UE::MessagingRpc::Tests::FProbe>(Bus.ToSharedRef());
}

void FMessageRpcSpec::CreateServer()
{
	Handler = MakeShared<UE::MessagingRpc::Tests::FTestHandler>();

	IMessagingRpcModule& RpcModule = FModuleManager::LoadModuleChecked<IMessagingRpcModule>(TEXT("MessagingRpc"));
	Server = RpcModule.CreateRpcServer(TEXT("MessageRpcSpecServer"), Bus.ToSharedRef());
	Server->RegisterHandler<FMessageRpcTestEcho>(Handler.Get(), &UE::MessagingRpc::Tests::FTestHandler::HandleEcho);
}

void FMessageRpcSpec::CreateClient(const FMessageAddress& ServerAddress)
{
	IMessagingRpcModule& RpcModule = FModuleManager::LoadModuleChecked<IMessagingRpcModule>(TEXT("MessagingRpc"));
	Client = RpcModule.CreateRpcClient(TEXT("MessageRpcSpecClient"), Bus.ToSharedRef());
	Client->Connect(ServerAddress);
}

void FMessageRpcSpec::TearDown()
{
	// Waits that already finished removed themselves; removing those handles again is harmless.
	for (const FTSTicker::FDelegateHandle& Handle : WaitTickers)
	{
		FTSTicker::RemoveTicker(Handle);
	}
	WaitTickers.Reset();

	// The workers never wait on the game thread, so blocking here is safe.
	for (TFuture<void>& Worker : Workers)
	{
		Worker.Wait();
	}
	Workers.Reset();

	// The server holds a raw pointer to the handler, so it goes first.
	Client.Reset();
	Server.Reset();
	Handler.Reset();
	Probe.Reset();

	if (Bus.IsValid())
	{
		Bus->Shutdown();
		Bus.Reset();
	}
}

void FMessageRpcSpec::SendEcho(const FGuid& CallId, int32 Value)
{
	FMessageRpcTestEchoRequest* Request = FMessageEndpoint::MakeMessage<FMessageRpcTestEchoRequest>(Value);
	Request->CallId = CallId;
	Probe->Send(Request, Server->GetAddress());
}

void FMessageRpcSpec::SendCancel(const FGuid& CallId)
{
	Probe->Send(FMessageEndpoint::MakeMessage<FMessageRpcCancel>(CallId), Server->GetAddress());
}

void FMessageRpcSpec::WaitUntil(TFunction<bool()> Predicate, double TimeoutSeconds, TFunction<void(bool)> Then)
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	WaitTickers.Add(FTSTicker::GetCoreTicker().AddTicker(TEXT("MessageRpcSpecWait"), 0.0f,
		[Predicate = MoveTemp(Predicate), Then = MoveTemp(Then), Deadline](float)
		{
			const bool bHeld = Predicate();
			if (!bHeld && FPlatformTime::Seconds() < Deadline)
			{
				return true;
			}
			Then(bHeld);
			return false;
		}));
}

void FMessageRpcSpec::WaitFor(double Seconds, TFunction<void()> Then)
{
	WaitUntil([] { return false; }, Seconds, [Then = MoveTemp(Then)](bool) { Then(); });
}


void FMessageRpcSpec::Define()
{
	using namespace UE::MessagingRpc::Tests;

	const FTimespan ShortTimeout = FTimespan::FromSeconds(10.0);

	AfterEach([this]()
	{
		TearDown();
	});

	Describe(TEXT("Server"), [this, ShortTimeout]()
	{
		BeforeEach([this]()
		{
			CreateBus();
			CreateServer();
		});

		LatentIt(TEXT("replies to a request with the handler's result"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			const FGuid CallId = FGuid::NewGuid();
			SendEcho(CallId, 7);

			WaitUntil([this, CallId] { return Probe->Num(FMessageRpcTestEchoResponse::StaticStruct(), CallId) > 0; }, 5.0,
				[this, CallId, Done](bool bReplied)
				{
					TestTrue(TEXT("A reply arrived"), bReplied);
					const TArray<FProbe::FReceived> Replies = Probe->Received(FMessageRpcTestEchoResponse::StaticStruct(), CallId);
					if (Replies.Num() > 0)
					{
						TestEqual(TEXT("Reply carries the handler's result"), Replies[0].Value, 7);
					}
					TestEqual(TEXT("Handler ran once"), Handler->NumEchoCalls.load(), 1);
					Done.Execute();
				});
		});

		LatentIt(TEXT("cancels a pending call's result and never replies to it"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<FDeferredResult> Deferred = MakeShared<FDeferredResult>();
			Handler->EchoBehavior = [Deferred](const FMessageRpcTestEchoRequest&) { return Deferred->Take(); };

			const FGuid CallId = FGuid::NewGuid();
			SendEcho(CallId, 1);

			WaitUntil([this] { return Handler->NumEchoCalls.load() == 1; }, 5.0, [this, CallId, Deferred, Done](bool bRan)
			{
				TestTrue(TEXT("Handler ran"), bRan);
				SendCancel(CallId);

				WaitUntil([Deferred] { return Deferred->WasCancelled(); }, 5.0, [this, CallId, Deferred, Done](bool bCancelled)
				{
					TestTrue(TEXT("The handler's task was cancelled"), bCancelled);

					// Completing it now must not produce a reply.
					Deferred->Complete(9);
					WaitFor(0.5, [this, CallId, Done]()
					{
						TestEqual(TEXT("No reply for a cancelled call"), Probe->Num(FMessageRpcTestEchoResponse::StaticStruct(), CallId), 0);
						Done.Execute();
					});
				});
			});
		});

		LatentIt(TEXT("sends progress while a call is pending"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<FDeferredResult> Deferred = MakeShared<FDeferredResult>();
			Handler->EchoBehavior = [Deferred](const FMessageRpcTestEchoRequest&) { return Deferred->Take(); };

			const FGuid CallId = FGuid::NewGuid();
			SendEcho(CallId, 1);

			WaitUntil([this, CallId] { return Probe->Num(FMessageRpcProgress::StaticStruct(), CallId) > 0; }, 5.0,
				[this, Deferred, Done](bool bProgress)
				{
					TestTrue(TEXT("Progress arrived for the pending call"), bProgress);
					Deferred->Complete(0);
					Done.Execute();
				});
		});

		LatentIt(TEXT("ignores a request without a handler when no no-handler delegate is bound"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			FMessageRpcTestOtherRequest* Request = FMessageEndpoint::MakeMessage<FMessageRpcTestOtherRequest>();
			const FGuid CallId = FGuid::NewGuid();
			Request->CallId = CallId;
			Probe->Send(Request, Server->GetAddress());

			WaitFor(0.5, [this, CallId, Done]()
			{
				TestEqual(TEXT("No unhandled notification"), Probe->Num(FMessageRpcUnhandled::StaticStruct(), CallId), 0);
				Done.Execute();
			});
		});

		LatentIt(TEXT("notifies the caller of a request without a handler when a no-handler delegate is bound"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<FTopLevelAssetPath> ReportedType = MakeShared<FTopLevelAssetPath>();
			Server->OnNoHandlerWithPathName().BindLambda([ReportedType](const FTopLevelAssetPath& MessageType)
			{
				*ReportedType = MessageType;
			});

			FMessageRpcTestOtherRequest* Request = FMessageEndpoint::MakeMessage<FMessageRpcTestOtherRequest>();
			const FGuid CallId = FGuid::NewGuid();
			Request->CallId = CallId;
			Probe->Send(Request, Server->GetAddress());

			WaitUntil([this, CallId] { return Probe->Num(FMessageRpcUnhandled::StaticStruct(), CallId) > 0; }, 5.0,
				[this, ReportedType, Done](bool bNotified)
				{
					TestTrue(TEXT("The caller was told the request was unhandled"), bNotified);
					TestTrue(TEXT("The delegate saw the request type"),
						*ReportedType == FMessageRpcTestOtherRequest::StaticStruct()->GetStructPathName());
					Done.Execute();
				});
		});

		LatentIt(TEXT("runs a handler that the no-handler delegate registers"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			// Registering from inside the delegate also checks that it runs without the server's lock held.
			Server->OnNoHandlerWithPathName().BindLambda([this](const FTopLevelAssetPath&)
			{
				Server->RegisterHandler<FMessageRpcTestOther>(Handler.Get(), &FTestHandler::HandleOther);
			});

			FMessageRpcTestOtherRequest* Request = FMessageEndpoint::MakeMessage<FMessageRpcTestOtherRequest>();
			const FGuid CallId = FGuid::NewGuid();
			Request->CallId = CallId;
			Probe->Send(Request, Server->GetAddress());

			WaitUntil([this, CallId] { return Probe->Num(FMessageRpcTestOtherResponse::StaticStruct(), CallId) > 0; }, 5.0,
				[this, CallId, Done](bool bReplied)
				{
					TestTrue(TEXT("The late-registered handler answered"), bReplied);
					TestEqual(TEXT("Handler ran once"), Handler->NumOtherCalls.load(), 1);
					TestEqual(TEXT("No unhandled notification"), Probe->Num(FMessageRpcUnhandled::StaticStruct(), CallId), 0);
					Done.Execute();
				});
		});

	});

	Describe(TEXT("Client"), [this, ShortTimeout]()
	{
		BeforeEach([this]()
		{
			CreateBus();
			CreateClient(Probe->GetAddress());
		});

		LatentIt(TEXT("completes a call with the server's reply"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			Probe->bAnswerEcho = true;
			TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(5));

			WaitUntil([Result] { return Result->GetFuture().IsReady(); }, 5.0, [this, Result, Done](bool bReady)
			{
				TestTrue(TEXT("The call completed"), bReady);
				if (bReady)
				{
					TestEqual(TEXT("With the server's result"), Result->GetFuture().Get(), 5);
					TestTrue(TEXT("And the task completed"), Result->GetTask()->GetTaskState() == EAsyncTaskState::Completed);
				}
				Done.Execute();
			});
		});

		LatentIt(TEXT("does not resend a call before a full retry interval has passed"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			// Let the client's retry ticker get part-way through its interval first: a call made just before a tick
			// must still not be resent on that tick.
			WaitFor(0.7 * MESSAGE_RPC_RETRY_INTERVAL, [this, Done]()
			{
				TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(1));

				WaitFor(0.9 * MESSAGE_RPC_RETRY_INTERVAL, [this, Result, Done]()
				{
					TestEqual(TEXT("Sent once within the retry interval"), Probe->Num(FMessageRpcTestEchoRequest::StaticStruct()), 1);
					TestFalse(TEXT("The call is still pending"), Result->GetFuture().IsReady());
					Done.Execute();
				});
			});
		});

		LatentIt(TEXT("resends an unanswered call with the same CallId"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(1));

			WaitUntil([this] { return Probe->Num(FMessageRpcTestEchoRequest::StaticStruct()) >= 2; }, MESSAGE_RPC_RETRY_TIMEOUT,
				[this, Result, Done](bool bResent)
				{
					TestTrue(TEXT("The call was resent"), bResent);
					TestFalse(TEXT("The call is still pending"), Result->GetFuture().IsReady());
					const TArray<FProbe::FReceived> Requests = Probe->Received(FMessageRpcTestEchoRequest::StaticStruct());
					if (Requests.Num() >= 2)
					{
						TestTrue(TEXT("Under the same CallId"), Requests[1].CallId == Requests[0].CallId);
					}
					Done.Execute();
				});
		});

		LatentIt(TEXT("times out an unanswered call with the default result"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			const double Start = FPlatformTime::Seconds();
			TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(8));

			WaitUntil([Result] { return Result->GetFuture().IsReady(); }, MESSAGE_RPC_RETRY_TIMEOUT + 3.0, [this, Result, Start, Done](bool bReady)
			{
				TestTrue(TEXT("The call resolved"), bReady);
				if (bReady)
				{
					TestEqual(TEXT("With the default result"), Result->GetFuture().Get(), 0);
					TestTrue(TEXT("As a failed task"), Result->GetTask()->GetTaskState() == EAsyncTaskState::Failed);
					TestTrue(TEXT("Not before the timeout"), FPlatformTime::Seconds() - Start >= MESSAGE_RPC_RETRY_TIMEOUT);
				}
				Done.Execute();
			});
		});

		It(TEXT("fails in-flight calls when disconnected"), [this]()
		{
			TAsyncResult<int32> Result = Client->Call<FMessageRpcTestEcho>(4);
			Client->Disconnect();

			TestFalse(TEXT("Disconnected"), Client->IsConnected());
			TestTrue(TEXT("The call resolved immediately"), Result.GetFuture().IsReady());
			if (Result.GetFuture().IsReady())
			{
				TestEqual(TEXT("With the default result"), Result.GetFuture().Get(), 0);
			}
		});

		LatentIt(TEXT("resolves a cancelled call with the default result and tells the server"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TAsyncResult<int32> Result = Client->Call<FMessageRpcTestEcho>(4);
			Result.GetTask()->Cancel();

			TestTrue(TEXT("The call resolved"), Result.GetFuture().IsReady());
			if (Result.GetFuture().IsReady())
			{
				TestEqual(TEXT("With the default result"), Result.GetFuture().Get(), 0);
			}
			TestTrue(TEXT("As a cancelled task"), Result.GetTask()->GetTaskState() == EAsyncTaskState::Cancelled);

			auto CancelArrived = [this]()
			{
				return Probe->Num(FMessageRpcTestEchoRequest::StaticStruct()) > 0 && Probe->Num(FMessageRpcCancel::StaticStruct()) > 0;
			};

			WaitUntil(CancelArrived, 5.0, [this, Done](bool bArrived)
			{
				TestTrue(TEXT("The server was told"), bArrived);
				if (bArrived)
				{
					const FGuid CallId = Probe->Received(FMessageRpcTestEchoRequest::StaticStruct())[0].CallId;
					TestEqual(TEXT("About the cancelled call"), Probe->Num(FMessageRpcCancel::StaticStruct(), CallId), 1);
				}
				Done.Execute();
			});
		});

		It(TEXT("ignores a cancel of a call that has already finished"), [this]()
		{
			TAsyncResult<int32> Result = Client->Call<FMessageRpcTestEcho>(4);
			Client->Disconnect();
			Result.GetTask()->Cancel();

			TestTrue(TEXT("The call stays failed"), Result.GetTask()->GetTaskState() == EAsyncTaskState::Failed);
		});

		It(TEXT("ignores a cancel made after the client is destroyed"), [this]()
		{
			TAsyncResult<int32> Result = Client->Call<FMessageRpcTestEcho>(4);
			Client.Reset();

			TestTrue(TEXT("Destroying the client resolved the call"), Result.GetFuture().IsReady());

			// Would run CancelCall on the destroyed client if the call still referred to it.
			Result.GetTask()->Cancel();
			TestTrue(TEXT("The call stays failed"), Result.GetTask()->GetTaskState() == EAsyncTaskState::Failed);
		});

		LatentIt(TEXT("accepts calls from several threads at once"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			Probe->bAnswerEcho = true;

			constexpr int32 NumThreads = 4;
			constexpr int32 CallsPerThread = 100;

			struct FShared
			{
				FCriticalSection Lock;
				TArray<TPair<int32, TSharedRef<TAsyncResult<int32>>>> Results;
				std::atomic<int32> NumThreadsDone = 0;
			};
			TSharedRef<FShared> Shared = MakeShared<FShared>();

			// The calls are made on worker threads while the game thread keeps receiving replies and running the
			// client's retry ticker against the same call table, so nothing here may block the game thread until the
			// test has had its chance to interleave.
			for (int32 ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
			{
				Workers.Add(Async(EAsyncExecution::ThreadPool, [RpcClient = Client, Shared, ThreadIndex]() mutable
				{
					for (int32 CallIndex = 0; CallIndex < CallsPerThread; ++CallIndex)
					{
						const int32 Value = ThreadIndex * CallsPerThread + CallIndex + 1;
						TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(RpcClient->Call<FMessageRpcTestEcho>(Value));
						{
							FScopeLock Lock(&Shared->Lock);
							Shared->Results.Emplace(Value, Result);
						}
						FPlatformProcess::Sleep(0.001f);
					}

					// Drop this worker's client reference before reporting done. The fixture keeps its own until
					// TearDown, which waits for the workers first, so the client is never destroyed on a pool thread.
					RpcClient.Reset();
					++Shared->NumThreadsDone;
				}));
			}

			auto AllAnswered = [Shared]()
			{
				if (Shared->NumThreadsDone.load() != NumThreads)
				{
					return false;
				}
				FScopeLock Lock(&Shared->Lock);
				for (const TPair<int32, TSharedRef<TAsyncResult<int32>>>& Entry : Shared->Results)
				{
					if (!Entry.Value->GetFuture().IsReady())
					{
						return false;
					}
				}
				return true;
			};

			WaitUntil(AllAnswered, 8.0, [this, Shared, Done](bool bAllAnswered)
			{
				TestTrue(TEXT("Every call completed"), bAllAnswered);

				FScopeLock Lock(&Shared->Lock);
				TestEqual(TEXT("Every call was made"), Shared->Results.Num(), NumThreads * CallsPerThread);

				int32 NumWrong = 0;
				for (const TPair<int32, TSharedRef<TAsyncResult<int32>>>& Entry : Shared->Results)
				{
					if (!Entry.Value->GetFuture().IsReady() || Entry.Value->GetFuture().Get() != Entry.Key)
					{
						++NumWrong;
					}
				}
				TestEqual(TEXT("Every call got its own result"), NumWrong, 0);
				Done.Execute();
			});
		});
	});

	Describe(TEXT("EndToEnd"), [this, ShortTimeout]()
	{
		BeforeEach([this]()
		{
			CreateBus();
			CreateServer();
			CreateClient(Server->GetAddress());
		});

		LatentIt(TEXT("round-trips a call"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(11));

			WaitUntil([Result] { return Result->GetFuture().IsReady(); }, 5.0, [this, Result, Done](bool bReady)
			{
				TestTrue(TEXT("The call completed"), bReady);
				if (bReady)
				{
					TestEqual(TEXT("With the handler's result"), Result->GetFuture().Get(), 11);
				}
				TestEqual(TEXT("Handler ran once"), Handler->NumEchoCalls.load(), 1);
				Done.Execute();
			});
		});

		LatentIt(TEXT("completes a call whose handler answers asynchronously"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<FDeferredResult> Deferred = MakeShared<FDeferredResult>();
			Handler->EchoBehavior = [Deferred](const FMessageRpcTestEchoRequest&) { return Deferred->Take(); };

			TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(1));

			WaitUntil([this] { return Handler->NumEchoCalls.load() == 1; }, 5.0, [this, Deferred, Result, Done](bool bRan)
			{
				TestTrue(TEXT("Handler ran"), bRan);
				TestFalse(TEXT("The call is still pending"), Result->GetFuture().IsReady());
				Deferred->Complete(99);

				WaitUntil([Result] { return Result->GetFuture().IsReady(); }, 5.0, [this, Result, Done](bool bReady)
				{
					TestTrue(TEXT("The call completed"), bReady);
					if (bReady)
					{
						TestEqual(TEXT("With the deferred result"), Result->GetFuture().Get(), 99);
					}
					Done.Execute();
				});
			});
		});

		LatentIt(TEXT("propagates a client cancel to the handler's task"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<FDeferredResult> Deferred = MakeShared<FDeferredResult>();
			Handler->EchoBehavior = [Deferred](const FMessageRpcTestEchoRequest&) { return Deferred->Take(); };

			TSharedRef<TAsyncResult<int32>> Result = MakeShared<TAsyncResult<int32>>(Client->Call<FMessageRpcTestEcho>(1));

			WaitUntil([this] { return Handler->NumEchoCalls.load() == 1; }, 5.0, [this, Deferred, Result, Done](bool bRan)
			{
				TestTrue(TEXT("Handler ran"), bRan);
				Result->GetTask()->Cancel();

				WaitUntil([Deferred] { return Deferred->WasCancelled(); }, 5.0, [this, Done](bool bCancelled)
				{
					TestTrue(TEXT("The server cancelled the handler's task"), bCancelled);
					Done.Execute();
				});
			});
		});

		LatentIt(TEXT("times out a call the server has no handler for"), ShortTimeout, [this](const FDoneDelegate& Done)
		{
			TSharedRef<TAsyncResult<bool>> Result = MakeShared<TAsyncResult<bool>>(Client->Call<FMessageRpcTestOther>());

			WaitUntil([Result] { return Result->GetFuture().IsReady(); }, MESSAGE_RPC_RETRY_TIMEOUT + 3.0, [this, Result, Done](bool bReady)
			{
				TestTrue(TEXT("The call resolved"), bReady);
				if (bReady)
				{
					TestFalse(TEXT("With the default result"), Result->GetFuture().Get());
				}
				Done.Execute();
			});
		});
	});
}

#endif // WITH_TESTS
