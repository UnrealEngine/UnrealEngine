// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HttpResultCallback.h"
#include "HttpServerResponse.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FModelContextProtocolServer;
struct IModelContextProtocolTool;

namespace UE::ModelContextProtocol
{
	// One captured OnComplete write produced while servicing a tools/call. Records the fields the
	// framing tests care about so assertions can run after the (synchronous) call returns.
	struct FCapturedResponse
	{
		EHttpServerResponseFlags Flags = EHttpServerResponseFlags::None;
		FString ContentType;
		FString Body;
	};

	// Test-only accessor for `FModelContextProtocolServer` privates. Friended by the production class.
	// Implementations live in the production module so they can touch private state without DLL exports
	// leaking onto the production class itself.
	class FServerAccessor
	{
	public:
		// Inject one Initialized session that owns a single ActiveRequest whose EventStreamWrite is the given callback.
		static MODELCONTEXTPROTOCOL_API void AddInitializedSessionWithEventStream(FModelContextProtocolServer& Server, const FHttpResultCallback& StreamWrite);

		// Drive the server's per-frame tick once.
		static MODELCONTEXTPROTOCOL_API void Tick(FModelContextProtocolServer& Server, float DeltaTime);

		// Peek whether a `tools/list_changed` broadcast is currently scheduled but not yet drained.
		static MODELCONTEXTPROTOCOL_API bool IsBroadcastScheduled(const FModelContextProtocolServer& Server);

		// Drive a single tools/call against an Initialized session and capture every response the server
		// writes, in order. The tool runs synchronously (default RunAsync), so all writes have landed by
		// the time this returns. When bWithProgressToken is true the call params carry a _meta.progressToken,
		// selecting the streaming (text/event-stream) path; otherwise the single application/json path.
		// RequestId is fixed to a string ("test-call") - sufficient for a single in-flight call.
		static MODELCONTEXTPROTOCOL_API TArray<FCapturedResponse> RunToolCallAndCaptureResponses(
			FModelContextProtocolServer& Server,
			const TSharedRef<IModelContextProtocolTool>& Tool,
			bool bWithProgressToken);
	};
}
