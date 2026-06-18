// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolServerAccessor.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolResults.h"
#include "Mocks/MockModelContextProtocolTool.h"

#include "HttpResultCallback.h"
#include "HttpServerResponse.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// ---------------------------------------------------------------------------
// FModelContextProtocolServerScheduleToolsListChangedBroadcastTests
//
// Verifies that `ScheduleToolsListChangedBroadcast` defers its SSE write to the
// next `Tick`, so that callers on the stack of an in-flight tool handler cannot
// reenter the HTTP connection state machine mid-write.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerScheduleToolsListChangedBroadcastTests, "AIAssistant.ModelContextProtocol.Server.ScheduleToolsListChangedBroadcast", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolServerScheduleToolsListChangedBroadcastTests)

void FModelContextProtocolServerScheduleToolsListChangedBroadcastTests::Define()
{
	using namespace UE::ModelContextProtocol;

	It("must not invoke EventStreamWrite synchronously; the write must happen on the next Tick", [this]()
	{
		FModelContextProtocolServer Server;

		int32 SyncWrites = 0;
		int32 TickedWrites = 0;
		bool bTickPhase = false;

		FHttpResultCallback Spy = [&](TUniquePtr<FHttpServerResponse>&& Response)
		{
			if (bTickPhase) { ++TickedWrites; } else { ++SyncWrites; }
		};

		FServerAccessor::AddInitializedSessionWithEventStream(Server, Spy);

		Server.ScheduleToolsListChangedBroadcast();
		TestEqual("No synchronous write from ScheduleToolsListChangedBroadcast", SyncWrites, 0);
		TestEqual("No ticked write yet", TickedWrites, 0);

		bTickPhase = true;
		FServerAccessor::Tick(Server, 0.016f);
		TestEqual("Synchronous count unchanged after Tick", SyncWrites, 0);
		TestEqual("Ticked write delivered exactly once", TickedWrites, 1);

		// Subsequent ticks must not redeliver the broadcast.
		FServerAccessor::Tick(Server, 0.016f);
		TestEqual("No additional ticked writes from idle ticks", TickedWrites, 1);
	});

	It("must drain the schedule flag on Tick even when there are no sessions", [this]()
	{
		FModelContextProtocolServer Server;

		Server.ScheduleToolsListChangedBroadcast();
		TestTrue("Flag is set after scheduling", FServerAccessor::IsBroadcastScheduled(Server));

		FServerAccessor::Tick(Server, 0.016f);
		TestFalse("Flag is cleared after Tick with no sessions", FServerAccessor::IsBroadcastScheduled(Server));
	});
}

// ---------------------------------------------------------------------------
// FModelContextProtocolServerUrlPathTests
//
// Verifies that `FModelContextProtocolServer::Start` rejects misconfigured
// URL paths before they reach `FHttpRouter::BindRoute` and trip the
// `HttpPath.IsValidPath()` assertion.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerUrlPathTests, "AIAssistant.ModelContextProtocol.Server.UrlPath", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	TUniquePtr<FModelContextProtocolServer> Server;
	// Arbitrary value: every case in this spec calls Start with an invalid path and bails
	// before FHttpServerModule::GetHttpRouter is touched, so no listener is ever bound.
	static constexpr uint32 TestPort = 15872;
END_DEFINE_SPEC(FModelContextProtocolServerUrlPathTests)

void FModelContextProtocolServerUrlPathTests::Define()
{
	BeforeEach([this]()
	{
		Server = MakeUnique<FModelContextProtocolServer>();
	});

	AfterEach([this]()
	{
		Server.Reset();
	});

	Describe("Start with an invalid UrlPath", [this]()
	{
		// Each invalid-path case emits a `LogModelContextProtocol: Error: Invalid MCP server URL path ...`
		// from the validation path. That is the expected behaviour; allow-list it so the automation
		// framework doesn't flag the deliberate error log as a test failure. 
		const FString InvalidPathLogPattern = TEXT("Invalid MCP server URL path");

		It("should not start the server when UrlPath is empty", [this, InvalidPathLogPattern]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			Server->Start(TestPort, TEXT(""));
			TestFalse("IsRunning after empty path", Server->IsRunning());
		});

		It("should not start the server when UrlPath lacks the leading slash", [this, InvalidPathLogPattern]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			Server->Start(TestPort, TEXT("mcp"));
			TestFalse("IsRunning after path without leading slash", Server->IsRunning());
		});

		It("should not start the server when UrlPath is just root", [this, InvalidPathLogPattern]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			Server->Start(TestPort, TEXT("/"));
			TestFalse("IsRunning after root path", Server->IsRunning());
		});

		It("should not start the server when UrlPath contains a disallowed character", [this, InvalidPathLogPattern]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			Server->Start(TestPort, TEXT("/mcp api"));
			TestFalse("IsRunning after path with space", Server->IsRunning());
		});

		It("should not start the server when UrlPath contains a comma", [this, InvalidPathLogPattern]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			Server->Start(TestPort, TEXT("/mcp,v1"));
			TestFalse("IsRunning after path with comma", Server->IsRunning());
		});
	});
}

// ---------------------------------------------------------------------------
// FModelContextProtocolSettingsEnforceValidServerUrlPathTests
//
// Direct coverage for `UModelContextProtocolSettings::EnforceValidServerUrlPath`,
// the shared sanitiser called from the editor-side `PostEditChangeProperty`
// guard. Tests the logic without going through the UObject property machinery.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolSettingsEnforceValidServerUrlPathTests, "AIAssistant.ModelContextProtocol.Settings.EnforceValidServerUrlPath", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolSettingsEnforceValidServerUrlPathTests)

void FModelContextProtocolSettingsEnforceValidServerUrlPathTests::Define()
{
	const FString InvalidPathLogPattern = TEXT("not a valid HTTP path");
	const FString DefaultPath = UE::ModelContextProtocol::DefaultServerUrlPath;

	Describe("with an invalid path", [this, InvalidPathLogPattern, DefaultPath]()
	{
		It("should replace an empty path with the default", [this, InvalidPathLogPattern, DefaultPath]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			FString Path = TEXT("");
			UModelContextProtocolSettings::EnforceValidServerUrlPath(Path);
			TestEqual("Empty path reverted to default", Path, DefaultPath);
		});

		It("should replace a path missing the leading slash with the default", [this, InvalidPathLogPattern, DefaultPath]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			FString Path = TEXT("mcp");
			UModelContextProtocolSettings::EnforceValidServerUrlPath(Path);
			TestEqual("Path without leading slash reverted to default", Path, DefaultPath);
		});

		It("should replace the root path with the default", [this, InvalidPathLogPattern, DefaultPath]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			FString Path = TEXT("/");
			UModelContextProtocolSettings::EnforceValidServerUrlPath(Path);
			TestEqual("Root path reverted to default", Path, DefaultPath);
		});

		It("should replace a path with a disallowed character with the default", [this, InvalidPathLogPattern, DefaultPath]()
		{
			AddExpectedError(InvalidPathLogPattern, EAutomationExpectedErrorFlags::Contains, 1);
			FString Path = TEXT("/mcp api");
			UModelContextProtocolSettings::EnforceValidServerUrlPath(Path);
			TestEqual("Path with space reverted to default", Path, DefaultPath);
		});
	});

	Describe("with a valid path", [this]()
	{
		It("should leave '/mcp' unchanged", [this]()
		{
			FString Path = TEXT("/mcp");
			UModelContextProtocolSettings::EnforceValidServerUrlPath(Path);
			TestEqual("Valid '/mcp' unchanged", Path, TEXT("/mcp"));
		});

		It("should leave a nested valid path unchanged", [this]()
		{
			FString Path = TEXT("/api/mcp");
			UModelContextProtocolSettings::EnforceValidServerUrlPath(Path);
			TestEqual("Valid nested path unchanged", Path, TEXT("/api/mcp"));
		});
	});
}

// ---------------------------------------------------------------------------
// FModelContextProtocolServerToolCallFramingTests
//
// Verifies that `ProcessToolCallJsonRpcCall` chooses its response framing from
// whether the caller requested progress notifications:
//   - No progressToken: a single application/json response, Content-Length
//     framed, with no streaming flags. This is the framing an HTTP/1.1 client
//     can detect end-of-message on.
//   - progressToken present: the streaming text/event-stream path - an empty
//     first write that opens the SSE stream (MultipleWriteStream |
//     HasAdditionalWrites), then the result as a final SSE write
//     (MultipleWriteStream | SkipHeaderWrite, framed via Transfer-Encoding: chunked).
//
// Driven at the handler level via FServerAccessor with a synchronous tool, so
// both writes are captured deterministically without the unframed SSE body
// having to survive a real HTTP/1.1 client round-trip.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerToolCallFramingTests, "AIAssistant.ModelContextProtocol.Server.ToolCallFraming", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolServerToolCallFramingTests)

void FModelContextProtocolServerToolCallFramingTests::Define()
{
	using namespace UE::ModelContextProtocol;

	It("must answer a non-progress tools/call with a single framed application/json response", [this]()
	{
		FModelContextProtocolServer Server;
		TSharedRef<FMockModelContextProtocolTool> Tool = MakeShared<FMockModelContextProtocolTool>();

		const TArray<FCapturedResponse> Responses = FServerAccessor::RunToolCallAndCaptureResponses(Server, Tool, /*bWithProgressToken*/ false);

		if (TestEqual("Non-progress call writes exactly once", Responses.Num(), 1))
		{
			const FCapturedResponse& Response = Responses[0];
			TestTrue("Content-Type is application/json", Response.ContentType.Contains(TEXT("application/json")));
			TestFalse("Content-Type is not text/event-stream", Response.ContentType.Contains(TEXT("text/event-stream")));
			TestFalse("No MultipleWriteStream flag", EnumHasAnyFlags(Response.Flags, EHttpServerResponseFlags::MultipleWriteStream));
			TestFalse("No HasAdditionalWrites flag", EnumHasAnyFlags(Response.Flags, EHttpServerResponseFlags::HasAdditionalWrites));
			TestFalse("No SkipHeaderWrite flag", EnumHasAnyFlags(Response.Flags, EHttpServerResponseFlags::SkipHeaderWrite));
			// The framed JSON body carries the JSON-RPC envelope inline (no SSE "data:" prefix).
			TestTrue("Body carries the JSON-RPC result", Response.Body.Contains(TEXT("\"result\"")));
			TestFalse("Body is not SSE-framed", Response.Body.Contains(TEXT("data:")));
		}
	});

	It("must answer a progress tools/call with the streamed text/event-stream path", [this]()
	{
		FModelContextProtocolServer Server;
		TSharedRef<FMockModelContextProtocolTool> Tool = MakeShared<FMockModelContextProtocolTool>();

		const TArray<FCapturedResponse> Responses = FServerAccessor::RunToolCallAndCaptureResponses(Server, Tool, /*bWithProgressToken*/ true);

		if (TestEqual("Progress call writes twice (open stream, then result)", Responses.Num(), 2))
		{
			// Write 1: opens the SSE stream - empty body, MultipleWriteStream | HasAdditionalWrites.
			const FCapturedResponse& Open = Responses[0];
			TestTrue("First write is text/event-stream", Open.ContentType.Contains(TEXT("text/event-stream")));
			TestTrue("First write has MultipleWriteStream", EnumHasAnyFlags(Open.Flags, EHttpServerResponseFlags::MultipleWriteStream));
			TestTrue("First write has HasAdditionalWrites", EnumHasAnyFlags(Open.Flags, EHttpServerResponseFlags::HasAdditionalWrites));
			TestTrue("First write body is empty", Open.Body.IsEmpty());

			// Write 2: the result as the final SSE event - MultipleWriteStream | SkipHeaderWrite, no
			// HasAdditionalWrites. The engine HTTP server emits the chunked terminator (`0\r\n\r\n`)
			// after this body on the wire; the captured response reflects only what MCP sets here.
			const FCapturedResponse& Final = Responses[1];
			TestTrue("Final write is text/event-stream", Final.ContentType.Contains(TEXT("text/event-stream")));
			TestTrue("Final write has MultipleWriteStream", EnumHasAnyFlags(Final.Flags, EHttpServerResponseFlags::MultipleWriteStream));
			TestTrue("Final write has SkipHeaderWrite", EnumHasAnyFlags(Final.Flags, EHttpServerResponseFlags::SkipHeaderWrite));
			TestFalse("Final write does not request more writes", EnumHasAnyFlags(Final.Flags, EHttpServerResponseFlags::HasAdditionalWrites));
			TestTrue("Final write is SSE-framed", Final.Body.Contains(TEXT("data:")));
			TestTrue("Final write carries the JSON-RPC result", Final.Body.Contains(TEXT("\"result\"")));
		}
	});
}

// ---------------------------------------------------------------------------
// FModelContextProtocolServerGetUrlTests
//
// Pins `FModelContextProtocolServer::GetUrl`'s empty/non-empty contract directly
// rather than relying on the live-HTTP specs to exercise it transitively.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerGetUrlTests, "AIAssistant.ModelContextProtocol.Server.GetUrl", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	TUniquePtr<FModelContextProtocolServer> Server;
	// Distinct from the default 8000 so the editor's own MCP server can keep running while this spec executes.
	static constexpr uint32 TestPort = 15880;
END_DEFINE_SPEC(FModelContextProtocolServerGetUrlTests)

void FModelContextProtocolServerGetUrlTests::Define()
{
	BeforeEach([this]()
	{
		Server = MakeUnique<FModelContextProtocolServer>();
	});

	AfterEach([this]()
	{
		Server->Stop();
		Server.Reset();
	});

	It("should return an empty string when the server has never started", [this]()
	{
		TestTrue("GetUrl() returns empty before Start", Server->GetUrl().IsEmpty());
	});

	It("should return an empty string after Stop", [this]()
	{
		Server->Start(TestPort, TEXT("/mcp-test"));
		Server->Stop();
		TestTrue("GetUrl() returns empty after Stop", Server->GetUrl().IsEmpty());
	});

	It("should compose http://127.0.0.1:<port><path> from the live port and URL path", [this]()
	{
		const FString TestUrlPath = TEXT("/mcp-test");
		Server->Start(TestPort, TestUrlPath);
		const FString ExpectedUrl = FString::Printf(TEXT("http://127.0.0.1:%u%s"), TestPort, *TestUrlPath);
		TestEqual("GetUrl() composes from GetPort() + GetUrlPath()", Server->GetUrl(), ExpectedUrl);
	});
}

#endif
