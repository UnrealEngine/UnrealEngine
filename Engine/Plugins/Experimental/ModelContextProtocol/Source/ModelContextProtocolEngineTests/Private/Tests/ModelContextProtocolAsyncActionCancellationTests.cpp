// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolCancellationTestAction.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolServerAccessor.h"
#include "ModelContextProtocolSettings.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HttpServerRequest.h"
#include "IModelContextProtocolModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModelContextProtocolCancellationTestAction)

TArray<TWeakObjectPtr<UModelContextProtocolCancellationTestAction>> UModelContextProtocolCancellationTestAction::CreatedActions;

UModelContextProtocolCancellationTestAction::UModelContextProtocolCancellationTestAction()
{
	bAutoRegisterTool = false;
}

UModelContextProtocolCancellationTestAction* UModelContextProtocolCancellationTestAction::StartTestAction()
{
	UModelContextProtocolCancellationTestAction* Action = NewObject<UModelContextProtocolCancellationTestAction>();
	CreatedActions.Add(Action);
	return Action;
}

void UModelContextProtocolCancellationTestAction::Cancel()
{
	bCancelled = true;
	++CancellationCount;
	if (!bDeferCancellation)
	{
		Super::Cancel();
	}
}

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolAsyncActionCancellationTests, "AIAssistant.ModelContextProtocol.AsyncActionCancellation", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolAsyncActionCancellationTests)

void FModelContextProtocolAsyncActionCancellationTests::Define()
{
	for (const bool bWrapped : {false, true})
	{
		It(bWrapped ? TEXT("cancels only the disconnected session after refreshing wrapped tools and collecting garbage") : TEXT("cancels only the disconnected session after refreshing native tools and collecting garbage"), [this, bWrapped]()
		{
			using namespace UE::ModelContextProtocol;
			UModelContextProtocolSettings* Settings = GetMutableDefault<UModelContextProtocolSettings>();
			const bool bPreviousToolSearch = Settings->bEnableToolSearch;
			Settings->bEnableToolSearch = true;
			OnToolSearchEnabledChanged().Broadcast();
			ON_SCOPE_EXIT
			{
				Settings->bEnableToolSearch = bPreviousToolSearch;
				OnToolSearchEnabledChanged().Broadcast();
			};
			UModelContextProtocolCancellationTestAction* Defaults = GetMutableDefault<UModelContextProtocolCancellationTestAction>();
			Defaults->RegisterTool();
			ON_SCOPE_EXIT { Defaults->DeregisterTool(); };
			TSharedPtr<IModelContextProtocolTool> Tool = Defaults->GetRegisteredTool();
			if (!TestTrue("The async action tool registered", Tool.IsValid()))
			{
				return;
			}
			FModelContextProtocolServer Server;
			ON_SCOPE_EXIT
			{
				for (const TWeakObjectPtr<UModelContextProtocolCancellationTestAction>& Action : UModelContextProtocolCancellationTestAction::CreatedActions)
				{
					if (Action.IsValid())
					{
						Action->SetReadyToDestroy();
					}
				}
				UModelContextProtocolCancellationTestAction::CreatedActions.Reset();
			};
			const TSharedRef<FModelContextProtocolSession> FirstSession = FServerAccessor::AddInitializedSession(Server, TEXT("async-first"));
			const TSharedRef<FModelContextProtocolSession> SecondSession = FServerAccessor::AddInitializedSession(Server, TEXT("async-second"));
			const TSharedPtr<FJsonValue> ClientId = MakeShared<FJsonValueNumber>(1);
			const TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
			if (bWrapped)
			{
				Arguments->SetStringField(TEXT("tool_name"), Tool->GetName());
			}
			const FString ToolName = bWrapped ? TEXT("call_tool") : Tool->GetName();
			TSharedPtr<FHttpConnectionLiveness> Disconnected = MakeShared<FHttpConnectionLiveness>();
			FHttpServerRequest SecondRequest;
			SecondRequest.ConnectionLiveness = TWeakPtr<const FHttpConnectionLiveness>(Disconnected);
			FServerAccessor::RunToolCall(Server, FirstSession, ClientId, ToolName, FHttpServerRequest(), Arguments);
			FServerAccessor::RunToolCall(Server, SecondSession, ClientId, ToolName, SecondRequest, Arguments);
			if (!TestEqual("Both calls created async actions", UModelContextProtocolCancellationTestAction::CreatedActions.Num(), 2))
			{
				return;
			}
			const TWeakObjectPtr<UModelContextProtocolCancellationTestAction> FirstAction = UModelContextProtocolCancellationTestAction::CreatedActions[0];
			const TWeakObjectPtr<UModelContextProtocolCancellationTestAction> SecondAction = UModelContextProtocolCancellationTestAction::CreatedActions[1];
			const TWeakPtr<IModelContextProtocolTool> OriginalTool = Tool;
			Tool.Reset();
			IModelContextProtocolModule::GetChecked().RefreshTools();
			TestTrue("Refresh replaced the native adapter", Defaults->GetRegisteredTool() != OriginalTool.Pin());
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			if (!TestTrue("Both actions remain alive", FirstAction.IsValid() && SecondAction.IsValid()))
			{
				return;
			}
			TestTrue("Session identity distinguishes equal client ids", FirstAction->ToolRequestId != SecondAction->ToolRequestId);
			Disconnected.Reset();
			FServerAccessor::Tick(Server, 0.016f);
			TestFalse("The connected session's action keeps running", FirstAction->bCancelled);
			TestTrue("The disconnected session's action receives cancellation", SecondAction->bCancelled);
			TestEqual("The connected session retains its request", FirstSession->ActiveRequests.Num(), 1);
			TestTrue("The disconnected request retired", SecondSession->ActiveRequests.IsEmpty());
			TestTrue("The cancelled action completed and drained its marker", SecondSession->CancelledRequestsPendingCompletion.IsEmpty());
		});

		for (const bool bDestroyServer : {false, true})
		{
			const FString ScenarioName = FString::Printf(TEXT("retains a single %s invocation until delayed completion after %s"), bWrapped ? TEXT("wrapped") : TEXT("native"), bDestroyServer ? TEXT("server destruction") : TEXT("disconnect cancellation"));
			It(ScenarioName, [this, bWrapped, bDestroyServer]()
			{
				using namespace UE::ModelContextProtocol;
				UModelContextProtocolSettings* Settings = GetMutableDefault<UModelContextProtocolSettings>();
				const bool bPreviousToolSearch = Settings->bEnableToolSearch;
				Settings->bEnableToolSearch = true;
				OnToolSearchEnabledChanged().Broadcast();
				ON_SCOPE_EXIT
				{
					Settings->bEnableToolSearch = bPreviousToolSearch;
					OnToolSearchEnabledChanged().Broadcast();
				};
				UModelContextProtocolCancellationTestAction* Defaults = GetMutableDefault<UModelContextProtocolCancellationTestAction>();
				Defaults->RegisterTool();
				ON_SCOPE_EXIT { Defaults->DeregisterTool(); };
				const TWeakPtr<IModelContextProtocolTool> InnerTool = Defaults->GetRegisteredTool();
				if (!TestTrue("The native adapter registered", InnerTool.IsValid()))
				{
					return;
				}
				const FString NativeToolName = InnerTool.Pin()->GetName();
				const FString ToolName = bWrapped ? TEXT("call_tool") : NativeToolName;
				const TWeakPtr<IModelContextProtocolTool> DispatchedTool = IModelContextProtocolModule::GetChecked().FindTool(ToolName);
				TUniquePtr<FModelContextProtocolServer> Server = MakeUnique<FModelContextProtocolServer>();
				ON_SCOPE_EXIT
				{
					for (const TWeakObjectPtr<UModelContextProtocolCancellationTestAction>& Action : UModelContextProtocolCancellationTestAction::CreatedActions)
					{
						if (Action.IsValid())
						{
							Action->SetReadyToDestroy();
						}
					}
					UModelContextProtocolCancellationTestAction::CreatedActions.Reset();
				};
				const TSharedRef<FModelContextProtocolSession> Session = FServerAccessor::AddInitializedSession(*Server, TEXT("single-delayed-action"));
				const TSharedPtr<FJsonValue> ClientId = MakeShared<FJsonValueNumber>(1);
				const TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
				if (bWrapped)
				{
					Arguments->SetStringField(TEXT("tool_name"), NativeToolName);
				}
				TSharedPtr<FHttpConnectionLiveness> Connection = MakeShared<FHttpConnectionLiveness>();
				FHttpServerRequest Request;
				Request.ConnectionLiveness = TWeakPtr<const FHttpConnectionLiveness>(Connection);
				TestTrue("The request dispatched", FServerAccessor::RunToolCall(*Server, Session, ClientId, ToolName, Request, Arguments));
				if (!TestEqual("Exactly one action started", UModelContextProtocolCancellationTestAction::CreatedActions.Num(), 1))
				{
					return;
				}
				const TWeakObjectPtr<UModelContextProtocolCancellationTestAction> Action = UModelContextProtocolCancellationTestAction::CreatedActions[0];
				Action->bDeferCancellation = true;
				const FModelContextProtocolToolRequestId InvocationId = Action->ToolRequestId;
				IModelContextProtocolModule::GetChecked().RefreshTools();
				TestTrue("Refresh replaced the dispatched adapter", IModelContextProtocolModule::GetChecked().FindTool(ToolName) != DispatchedTool.Pin());
				Defaults->DeregisterTool();
				TestFalse("The native tool has no registration", IModelContextProtocolModule::GetChecked().FindTool(NativeToolName).IsValid());
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
				if (!TestTrue("The action survives refresh and GC", Action.IsValid()))
				{
					return;
				}
				if (bDestroyServer)
				{
					Server.Reset();
				}
				else
				{
					Connection.Reset();
					FServerAccessor::Tick(*Server, 0.016f);
					FServerAccessor::Tick(*Server, 0.016f);
					TestEqual("Cancellation waits for delayed completion", Session->CancelledRequestsPendingCompletion.Num(), 1);
				}
				TestTrue("Cancellation retired the request", Session->ActiveRequests.IsEmpty());
				if (bWrapped && DispatchedTool.IsValid())
				{
					DispatchedTool.Pin()->CancelAsync(InvocationId);
				}
				TestEqual("Cancellation reached the action once", Action->CancellationCount, 1);
				TestTrue("The dispatched adapter survives cancellation", DispatchedTool.IsValid());
				TestTrue("The inner adapter survives cancellation", InnerTool.IsValid());
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
				if (!TestTrue("The cancelled action survives GC until completion", Action.IsValid()))
				{
					return;
				}
				Action->SetReadyToDestroy();
				if (!bDestroyServer)
				{
					TestTrue("Delayed completion drained the cancellation marker", Session->CancelledRequestsPendingCompletion.IsEmpty());
				}
				TestFalse("Completion releases the dispatched adapter", DispatchedTool.IsValid());
				TestFalse("Completion releases the inner adapter", InnerTool.IsValid());
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
				TestFalse("Completion releases the action's GC protection", Action.IsValid());
			});
		}
	}
}

#endif
