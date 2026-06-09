// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolServerAccessor.h"

#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSession.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HttpServerRequest.h"
#include "Templates/SharedPointer.h"

namespace UE::ModelContextProtocol
{
	void FServerAccessor::AddInitializedSessionWithEventStream(FModelContextProtocolServer& Server, const FHttpResultCallback& StreamWrite)
	{
		TSharedPtr<FModelContextProtocolSession> Session = MakeShared<FModelContextProtocolSession>();
		Session->Status = EModelContextProtocolSessionStatus::Initialized;
		FModelContextProtocolToolRequestId RequestId(MakeShared<FJsonValueString>(TEXT("test")));
		FModelContextProtocolToolContext& Context = Session->ActiveRequests.Add(RequestId);
		Context.EventStreamWrite = StreamWrite;
		Server.Sessions.Add(Session);
	}

	TArray<FCapturedResponse> FServerAccessor::RunToolCallAndCaptureResponses(
		FModelContextProtocolServer& Server,
		const TSharedRef<IModelContextProtocolTool>& Tool,
		bool bWithProgressToken)
	{
		// A bare Initialized session is enough; ProcessToolCallJsonRpcCall only reads its ID and
		// ActiveRequests map. The tool must be discoverable via the module since the handler resolves
		// it through IModelContextProtocolModule::FindTool, so register it for the duration of the call.
		TSharedPtr<FModelContextProtocolSession> Session = MakeShared<FModelContextProtocolSession>();
		Session->ID = TEXT("accessor-session");
		Session->Status = EModelContextProtocolSessionStatus::Initialized;
		Server.Sessions.Add(Session);

		IModelContextProtocolModule& Module = IModelContextProtocolModule::GetChecked();
		Module.AddTool(Tool);

		// Build tools/call params: { "name": <tool>, "arguments": {}, ["_meta": { "progressToken": 1 }] }
		TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("name"), Tool->GetName());
		Params->SetObjectField(TEXT("arguments"), MakeShared<FJsonObject>());
		if (bWithProgressToken)
		{
			TSharedPtr<FJsonObject> Meta = MakeShared<FJsonObject>();
			Meta->SetField(TEXT("progressToken"), MakeShared<FJsonValueNumber>(1));
			Params->SetObjectField(TEXT("_meta"), Meta);
		}

		TArray<FCapturedResponse> Captured;
		FHttpResultCallback Capture = [&Captured](TUniquePtr<FHttpServerResponse>&& Response)
		{
			FCapturedResponse Entry;
			if (Response.IsValid())
			{
				Entry.Flags = Response->Flags;
				if (const TArray<FString>* ContentTypeValues = Response->Headers.Find(TEXT("content-type")))
				{
					if (!ContentTypeValues->IsEmpty())
					{
						Entry.ContentType = (*ContentTypeValues)[0];
					}
				}
				Entry.Body = FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Response->Body.GetData()), Response->Body.Num()));
			}
			Captured.Add(MoveTemp(Entry));
		};

		const TSharedPtr<FJsonValue> RequestId = MakeShared<FJsonValueString>(TEXT("test-call"));
		const FHttpServerRequest Request;
		Server.ProcessToolCallJsonRpcCall(Request, RequestId, Params, Session.ToSharedRef(), Capture);

		Module.RemoveTool(Tool);
		Server.Sessions.Remove(Session);

		return Captured;
	}

	void FServerAccessor::Tick(FModelContextProtocolServer& Server, float DeltaTime)
	{
		Server.Tick(DeltaTime);
	}

	bool FServerAccessor::IsBroadcastScheduled(const FModelContextProtocolServer& Server)
	{
		return Server.bToolsListChangedBroadcastScheduled;
	}
}
