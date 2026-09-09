// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolServerAccessor.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolResults.h"
#include "Mocks/MockModelContextProtocolTool.h"

#include "HttpResultCallback.h"
#include "HttpServerResponse.h"
#include "Math/NumericLimits.h"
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
		// Declared before the Server so it outlives the destructor's Stop(), which cancels the injected request and writes a terminating frame through the stored callback.
		int32 SyncWrites = 0;
		int32 TickedWrites = 0;
		bool bTickPhase = false;

		FHttpResultCallback Spy = [&](TUniquePtr<FHttpServerResponse>&& Response)
		{
			if (bTickPhase) { ++TickedWrites; } else { ++SyncWrites; }
		};

		FModelContextProtocolServer Server;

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
// FModelContextProtocolServerStartupTests
//
// Verifies listener failure, route failure, and restart handling in
// `FModelContextProtocolServer::Start`.
//
// Scope: this pins MCP's handling of a refused listener, not the refusal
// itself. A real port conflict is refused inside `FSocket::Bind`, the port
// below by the port-range guard, and the two converge on the same
// `bFailedToListen` branch of `GetHttpRouter`, which is where this spec starts.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerStartupTests, "AIAssistant.ModelContextProtocol.Server.Startup", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	TUniquePtr<FModelContextProtocolServer> Server;
	// One past the widest port a socket address accepts, so FHttpListener::StartListening refuses it. Two listeners on one port inside one process share a listener by design, so an in-process bind conflict cannot be staged. Matches HttpServerTests' own idiom for an unbindable port.
	static constexpr uint32 UnbindablePort = TNumericLimits<uint16>::Max() + 1;
	// Distinct from the default 8000 so the editor's own MCP server keeps running while this spec executes.
	static constexpr uint32 ServedPort = 15881;
	static constexpr uint32 DestinationPort = 15882;
END_DEFINE_SPEC(FModelContextProtocolServerStartupTests)

void FModelContextProtocolServerStartupTests::Define()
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

	// The engine's listener and module lines are suppressed rather than required: their wording and severity are not this spec's contract. Only the plugin's own refusal is asserted. The EULA notice rides every successful Start and is suppressed for the same reason.
	const auto ExpectRefusalNotices = [this]()
	{
		AddExpectedError(TEXT("HttpListener detected invalid port"), EAutomationExpectedErrorFlags::Contains, -1);
		AddExpectedError(TEXT("failed to start listening on port"), EAutomationExpectedErrorFlags::Contains, -1);
		AddExpectedError(TEXT("MCP server listener could not start on port"), EAutomationExpectedErrorFlags::Contains, 1);
	};

	const auto ExpectStartupNotices = [this]()
	{
		AddExpectedError(TEXT("Licensed Technology under the UE EULA"), EAutomationExpectedErrorFlags::Contains, -1);
		AddExpectedError(TEXT("stopping first"), EAutomationExpectedErrorFlags::Contains, -1);
	};

	It("should report not running when its listener cannot start", [this, ExpectRefusalNotices]()
	{
		ExpectRefusalNotices();

		Server->Start(UnbindablePort, UE::ModelContextProtocol::DefaultServerUrlPath);

		TestFalse("IsRunning after a listener start failure", Server->IsRunning());
		TestEqual("GetPort after a listener start failure", Server->GetPort(), 0u);
		TestTrue("GetUrlPath after a listener start failure", Server->GetUrlPath().IsEmpty());
		TestTrue("GetUrl after a listener start failure", Server->GetUrl().IsEmpty());
		TestFalse("Ticking after a listener start failure", UE::ModelContextProtocol::FServerAccessor::IsTicking(*Server));
	});

	It("should keep serving the port it holds when a restart onto an unbindable port is refused", [this, ExpectRefusalNotices, ExpectStartupNotices]()
	{
		ExpectRefusalNotices();
		ExpectStartupNotices();

		const FString ServedUrlPath = TEXT("/mcp-restart");
		Server->Start(ServedPort, ServedUrlPath);
		if (!TestTrue("Precondition: the server bound its port", Server->IsRunning()))
		{
			return;
		}

		Server->Start(UnbindablePort, UE::ModelContextProtocol::DefaultServerUrlPath);

		// Stop() ends every session and cancels every in-flight call, so a refused restart must not reach it.
		TestTrue("IsRunning after a refused restart", Server->IsRunning());
		TestEqual("GetPort after a refused restart", Server->GetPort(), ServedPort);
		TestEqual("GetUrlPath after a refused restart", Server->GetUrlPath(), ServedUrlPath);
	});

	It("should accept a restart onto the port it is already serving", [this, ExpectStartupNotices]()
	{
		ExpectStartupNotices();

		// Acquiring before the teardown asks the module for a port this same process holds, which must resolve to the listener already serving it rather than read as a conflict.
		Server->Start(ServedPort, TEXT("/mcp-first"));
		if (!TestTrue("Precondition: the server bound its port", Server->IsRunning()))
		{
			return;
		}

		Server->Start(ServedPort, TEXT("/mcp-second"));

		TestTrue("IsRunning after a same-port restart", Server->IsRunning());
		TestEqual("GetPort after a same-port restart", Server->GetPort(), ServedPort);
		TestEqual("GetUrlPath after a same-port restart", Server->GetUrlPath(), FString(TEXT("/mcp-second")));
	});

	It("should move a running server to a different available port", [this, ExpectStartupNotices]()
	{
		ExpectStartupNotices();

		Server->Start(ServedPort, TEXT("/mcp-first"));
		if (!TestTrue("Precondition: the server bound its first port", Server->IsRunning()))
		{
			return;
		}

		Server->Start(DestinationPort, TEXT("/mcp-second"));

		TestTrue("IsRunning after a different-port restart", Server->IsRunning());
		TestEqual("GetPort after a different-port restart", Server->GetPort(), DestinationPort);
		TestEqual("GetUrlPath after a different-port restart", Server->GetUrlPath(), FString(TEXT("/mcp-second")));
	});

	It("should report not running when another server owns its routes", [this]()
	{
		AddExpectedError(TEXT("Licensed Technology under the UE EULA"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedError(TEXT("MCP server could not bind all routes"), EAutomationExpectedErrorFlags::Contains, 1);

		FModelContextProtocolServer ExistingServer;
		ExistingServer.Start(ServedPort, UE::ModelContextProtocol::DefaultServerUrlPath);
		if (!TestTrue("Precondition: the existing server bound its routes", ExistingServer.IsRunning()))
		{
			return;
		}

		Server->Start(ServedPort, UE::ModelContextProtocol::DefaultServerUrlPath);

		TestTrue("Existing server remains running after duplicate route refusal", ExistingServer.IsRunning());
		TestFalse("Second server is not running after duplicate route refusal", Server->IsRunning());
		TestEqual("Second server has no port after duplicate route refusal", Server->GetPort(), 0u);
		TestTrue("Second server has no URL path after duplicate route refusal", Server->GetUrlPath().IsEmpty());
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

BEGIN_DEFINE_SPEC(FModelContextProtocolSettingsEnforceValidAdditionalAllowedOriginsTests, "AIAssistant.ModelContextProtocol.Settings.EnforceValidAdditionalAllowedOrigins", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolSettingsEnforceValidAdditionalAllowedOriginsTests)

void FModelContextProtocolSettingsEnforceValidAdditionalAllowedOriginsTests::Define()
{
	Describe("Additional Allowed Origins Validation", [this]()
	{
		It("should keep an entry the server would accept and drop every entry it would refuse", [this]()
		{
			// The validator and the matcher share TryParseBareOrigin, so an entry stored here is one IsOriginAllowed can match. Storing a shape the matcher refuses would leave the user a silent 403 and no log line.
			TArray<FString> Origins = {
				TEXT("https://tools.example.com"),
				TEXT("  https://spaced.example.com:8080/  "),
				TEXT("https://default.example.com:443"),
				TEXT("https://max.example.com:65535"),
				TEXT(""),
				TEXT("///"),
				TEXT("tools.example.com"),
				TEXT("http://:8080"),
				TEXT("https://tools.example.com:80abc"),
				TEXT("https://tools.example.com:65536"),
				TEXT("http://user@tools.example.com"),
				TEXT("https://tools.example.com/path"),
				TEXT("https://tools.example.com?q=1"),
				// The parser is the only gate in front of a verbatim echo into Access-Control-Allow-Origin, so a scheme carrying a control character must not reach it.
				TEXT("\r\nX-Evil:1://tools.example.com"),
				TEXT("1http://tools.example.com")
			};

			// Matched literally, because AddExpectedError treats its pattern as a regex by default and the `[:port]` in this message would parse as a bracket expression.
			AddExpectedError(TEXT("is not a scheme://host[:port] origin and was removed"), EAutomationExpectedErrorFlags::Contains, /*Occurrences*/ 0, /*IsRegex*/ false);
			UModelContextProtocolSettings::EnforceValidAdditionalAllowedOrigins(Origins);

			TestEqual("Should keep only the four well-formed entries and the blank row", Origins.Num(), 5);
			TestTrue("Should keep a bare origin", Origins.Contains(TEXT("https://tools.example.com")));
			TestTrue("Should normalize a padded entry rather than drop it", Origins.Contains(TEXT("https://spaced.example.com:8080")));
			TestTrue("Should remove the default HTTPS port", Origins.Contains(TEXT("https://default.example.com")));
			TestTrue("Should keep the largest valid port", Origins.Contains(TEXT("https://max.example.com:65535")));
			TestTrue("Should keep the blank row the array add button creates", Origins.Contains(FString()));
		});

		It("should validate settings after config reload", [this]()
		{
			UModelContextProtocolSettings* Settings = NewObject<UModelContextProtocolSettings>();
			Settings->ServerUrlPath = TEXT("not-a-path");
			Settings->AdditionalAllowedOrigins = {TEXT("not-an-origin")};

			AddExpectedError(TEXT("ServerUrlPath"), EAutomationExpectedErrorFlags::Contains, /*Occurrences*/ 0);
			AddExpectedError(TEXT("is not a scheme://host[:port] origin and was removed"), EAutomationExpectedErrorFlags::Contains, /*Occurrences*/ 0, /*IsRegex*/ false);
			Settings->PostReloadConfig(nullptr);

			TestEqual("Should restore the default server path", Settings->ServerUrlPath, UE::ModelContextProtocol::DefaultServerUrlPath);
			TestTrue("Should remove an invalid reloaded Origin", Settings->AdditionalAllowedOrigins.IsEmpty());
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

// ---------------------------------------------------------------------------
// FModelContextProtocolServerSessionTeardownTests
//
// Teardown used to drop the session without notifying any active tool, leaking whatever external state those
// tools held across RunAsync / CancelAsync.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerSessionTeardownTests, "AIAssistant.ModelContextProtocol.Server.SessionTeardown", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolServerSessionTeardownTests)

void FModelContextProtocolServerSessionTeardownTests::Define()
{
	using namespace UE::ModelContextProtocol;

	It("ProcessDeleteRequest cancels every active tool and removes the session", [this]()
	{
		FModelContextProtocolServer Server;

		const TSharedPtr<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		const FString SessionId = TEXT("delete-teardown-session");
		const FModelContextProtocolToolRequestId InjectedRequestId = FServerAccessor::AddInitializedSessionWithTool(Server, SessionId, MockTool);

		TestTrue("Session present before DELETE", FServerAccessor::HasSession(Server, SessionId));
		TestFalse("CancelAsync not called before DELETE", MockTool->bCancelAsyncCalled);

		FServerAccessor::ProcessDeleteRequestForSession(Server, SessionId);

		TestTrue("CancelAsync fired on the bound tool", MockTool->bCancelAsyncCalled);
		TestTrue("CancelAsync received the injected request id", MockTool->LastCancelledRequestId == InjectedRequestId);
		TestFalse("Session removed after DELETE", FServerAccessor::HasSession(Server, SessionId));
	});

	It("Stop cancels every active tool across every session", [this]()
	{
		FModelContextProtocolServer Server;

		const TSharedPtr<FMockModelContextProtocolTool> ToolA = MakeShared<FMockModelContextProtocolTool>();
		const TSharedPtr<FMockModelContextProtocolTool> ToolB = MakeShared<FMockModelContextProtocolTool>();
		const FModelContextProtocolToolRequestId InjectedRequestIdA = FServerAccessor::AddInitializedSessionWithTool(Server, TEXT("stop-session-a"), ToolA);
		const FModelContextProtocolToolRequestId InjectedRequestIdB = FServerAccessor::AddInitializedSessionWithTool(Server, TEXT("stop-session-b"), ToolB);

		TestFalse("ToolA CancelAsync not called before Stop", ToolA->bCancelAsyncCalled);
		TestFalse("ToolB CancelAsync not called before Stop", ToolB->bCancelAsyncCalled);

		FServerAccessor::StopServer(Server);

		TestTrue("ToolA CancelAsync fired on Stop", ToolA->bCancelAsyncCalled);
		TestTrue("ToolA received the correct request id", ToolA->LastCancelledRequestId == InjectedRequestIdA);
		TestTrue("ToolB CancelAsync fired on Stop", ToolB->bCancelAsyncCalled);
		TestTrue("ToolB received the correct request id", ToolB->LastCancelledRequestId == InjectedRequestIdB);
	});

	It("Unary async cancellation writes a JSON-RPC cancellation error so the client HTTP POST unblocks", [this]()
	{
		int32 CaptureCount = 0;
		FString CapturedBody;
		FString CapturedContentType;
		EHttpServerResponseFlags CapturedFlags = EHttpServerResponseFlags::None;
		FHttpResultCallback Spy = [&](TUniquePtr<FHttpServerResponse>&& Response)
		{
			++CaptureCount;
			if (Response.IsValid())
			{
				// A bodyless terminator has an empty Body whose GetData() is null; only convert with bytes.
				if (Response->Body.Num() > 0)
				{
					CapturedBody = FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Response->Body.GetData()), Response->Body.Num()));
				}
				CapturedFlags = Response->Flags;
				if (const TArray<FString>* ContentTypeValues = Response->Headers.Find(TEXT("content-type")))
				{
					if (!ContentTypeValues->IsEmpty())
					{
						CapturedContentType = (*ContentTypeValues)[0];
					}
				}
			}
		};

		FModelContextProtocolServer Server;

		const TSharedPtr<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		const FString SessionId = TEXT("unary-cancel-session");
		FServerAccessor::AddInitializedSessionWithTool(Server, SessionId, MockTool, Spy);

		FServerAccessor::ProcessDeleteRequestForSession(Server, SessionId);

		TestEqual("OnComplete invoked exactly once for the unary async cancel", CaptureCount, 1);
		TestTrue("Response body identifies as a JSON-RPC error", CapturedBody.Contains(TEXT("\"error\"")));
		TestTrue("Response body carries the InternalError code", CapturedBody.Contains(TEXT("-32603")));
		TestTrue("Response body identifies the cancellation reason", CapturedBody.Contains(TEXT("cancelled by the server")));
		TestTrue("Content-Type is application/json", CapturedContentType.Contains(TEXT("application/json")));
		TestFalse("Unary reply carries no streaming flags", EnumHasAnyFlags(CapturedFlags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::HasAdditionalWrites | EHttpServerResponseFlags::SkipHeaderWrite));
	});

	It("Streaming async cancellation writes a final SSE frame carrying the cancellation error", [this]()
	{
		int32 CaptureCount = 0;
		FString CapturedBody;
		FString CapturedContentType;
		EHttpServerResponseFlags CapturedFlags = EHttpServerResponseFlags::None;
		FHttpResultCallback Spy = [&](TUniquePtr<FHttpServerResponse>&& Response)
		{
			++CaptureCount;
			if (Response.IsValid())
			{
				// A bodyless terminator has an empty Body whose GetData() is null; only convert with bytes.
				if (Response->Body.Num() > 0)
				{
					CapturedBody = FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Response->Body.GetData()), Response->Body.Num()));
				}
				CapturedFlags = Response->Flags;
				if (const TArray<FString>* ContentTypeValues = Response->Headers.Find(TEXT("content-type")))
				{
					if (!ContentTypeValues->IsEmpty())
					{
						CapturedContentType = (*ContentTypeValues)[0];
					}
				}
			}
		};

		FModelContextProtocolServer Server;

		const TSharedPtr<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		const FString SessionId = TEXT("streaming-cancel-session");
		// Bind both channels to one spy, as production does by aliasing them on a streaming call: were the
		// mutual exclusion in CancelActiveRequest regressed into two independent writes, this counts them.
		FServerAccessor::AddInitializedSessionWithTool(Server, SessionId, MockTool, Spy, Spy);

		FServerAccessor::ProcessDeleteRequestForSession(Server, SessionId);

		TestEqual("Exactly one write across both channels for the streaming async cancel", CaptureCount, 1);
		TestTrue("Final SSE frame is an event: message data frame", CapturedBody.Contains(TEXT("data:")));
		TestTrue("Final SSE frame carries the InternalError code", CapturedBody.Contains(TEXT("-32603")));
		TestTrue("Final SSE frame identifies the cancellation reason", CapturedBody.Contains(TEXT("cancelled by the server")));
		TestTrue("Content-Type is text/event-stream", CapturedContentType.Contains(TEXT("text/event-stream")));
		// No HasAdditionalWrites, so the engine emits the chunked terminator and the stream closes.
		TestTrue("Final SSE frame has MultipleWriteStream", EnumHasAnyFlags(CapturedFlags, EHttpServerResponseFlags::MultipleWriteStream));
		TestTrue("Final SSE frame has SkipHeaderWrite", EnumHasAnyFlags(CapturedFlags, EHttpServerResponseFlags::SkipHeaderWrite));
		TestFalse("Final SSE frame does not request more writes", EnumHasAnyFlags(CapturedFlags, EHttpServerResponseFlags::HasAdditionalWrites));
	});

	It("Server-initiated teardown of a synchronously-completing tool writes exactly one cancellation terminator", [this]()
	{
		FModelContextProtocolServer Server;

		const TSharedRef<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		MockTool->bCompleteOnCancel = true;

		// The double-write hazard: the synchronous completion re-enters HandleToolResult (bailing, since DELETE unregisters the session first and FindSession fails) while the primitive also writes the terminator.
		const TArray<FCapturedResponse> Responses =
			FServerAccessor::RunDeferredToolCallThenCancel(Server, MockTool, /*bWithProgressToken*/false, /*bCancelViaDelete*/true);

		TestTrue("CancelAsync fired", MockTool->bCancelAsyncCalled);
		TestEqual("Exactly one write despite the tool completing inside CancelAsync", Responses.Num(), 1);
		if (Responses.Num() == 1)
		{
			TestTrue("The single write identifies the cancellation reason", Responses[0].Body.Contains(TEXT("cancelled by the server")));
		}
	});

	It("Client-initiated notifications/cancelled closes the connection without a JSON-RPC response", [this]()
	{
		FModelContextProtocolServer Server;

		const TSharedRef<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		MockTool->bCompleteOnCancel = true;

		// The same hazard on the client-cancel path, where the session stays registered so HandleToolResult bails on the removed entry instead, and the MCP spec allows only a bodyless terminator.
		const TArray<FCapturedResponse> Responses =
			FServerAccessor::RunDeferredToolCallThenCancel(Server, MockTool, /*bWithProgressToken*/false, /*bCancelViaDelete*/false);

		TestTrue("CancelAsync fired", MockTool->bCancelAsyncCalled);
		TestEqual("Exactly one transport terminator written", Responses.Num(), 1);
		if (Responses.Num() == 1)
		{
			// The accessor leaves Body empty when the response has no bytes, so a double-write regression's payload fails here.
			TestTrue("Terminator carries no JSON-RPC body", Responses[0].Body.IsEmpty());
		}
	});

	It("Rejects reissue of a cancelled request id until its tool completes, then allows it", [this]()
	{
		FModelContextProtocolServer Server;

		// No AddExpectedError here: the mid-drain rejection logs at Verbose, which the automation framework never captures.
		const TSharedRef<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		// The invocations must park in-flight so cancellation leaves the id draining and completions are driven late.
		MockTool->bDeferCompletion = true;

		// Reissued while draining it must be rejected, keeping CancelAsync unambiguous at the tool; reissued after the marker drains it must be accepted.
		const FReissuedRequestIdRaceResult Result =
			FServerAccessor::RunReissuedRequestIdRace(Server, MockTool, [&MockTool](int32 InvocationIndex)
			{
				MockTool->CompleteDeferredByOrder(InvocationIndex);
			});

		TestTrue("Reissue during drain is rejected with no new active entry", Result.bReissueDuringDrainRejected);
		TestTrue("Reissue after the tool completes is accepted", Result.bReissueAfterDrainAccepted);
		TestEqual("The cancelled connection is written only its terminator, not the stale late result", Result.FirstConnectionWrites, 1);
	});

	It("Does not answer a reissued request id with the cancelled invocation's result once the id is untracked", [this]()
	{
		FModelContextProtocolServer Server;

		const TSharedRef<FMockModelContextProtocolTool> MockTool = MakeShared<FMockModelContextProtocolTool>();
		MockTool->bDeferCompletion = true;

		// Past the cap a cancelled id goes untracked, so two invocations coexist under one id and only the serial keeps the cancelled one's result from answering the new call.
		const FUntrackedReissueStaleCompletionResult Result =
			FServerAccessor::RunUntrackedReissueStaleCompletion(Server, MockTool, [&MockTool](int32 InvocationIndex)
			{
				MockTool->CompleteDeferredByOrder(InvocationIndex);
			});

		TestTrue("An untracked cancelled id can be reissued", Result.bReissueAccepted);
		TestEqual("The cancelled invocation's late result is not written to the reissued call", Result.ReissuedWritesAfterStaleCompletion, 0);
		TestEqual("The reissued call is answered by its own completion", Result.ReissuedWritesAfterOwnCompletion, 1);
	});
}

#endif
