// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFWorkerCmdlineTests.h"

#include "E2E/MTFEnv.h"
#include "E2E/MTFOpDispatcher.h"
#include "E2E/MTFProjectSettings.h"
#include "E2E/MTFRoles.h"
#include "E2E/MTFScopedCommandLine.h"
#include "E2E/MTFWorkerLaunchTestHook.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "ModularTestSuite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFWorkerCmdlineTests)

// Runs of blanks become one blank, so padded settings can be compared as the args they hold
static FString CollapseBlanks(const FString& Line)
{
	FString Result = Line;
	while (Result.ReplaceInline(TEXT("  "), TEXT(" ")) > 0)
	{
	}
	return Result;
}

// Blanks the project settings' extra worker args for a scope and puts them back; the test sets the ones it needs on Settings
struct FScopedBlankWorkerArgSettings
{
	FScopedBlankWorkerArgSettings()
		: Settings(GetMutableDefault<UModularTestFrameworkProjectSettings>())
		, SavedServerArgs(Settings->ServerWorkerExtraArgs)
		, SavedClientArgs(Settings->ClientWorkerExtraArgs)
		, SavedAdditionalServerArgs(Settings->AdditionalServerWorkerExtraArgs)
		, SavedAdditionalClientArgs(Settings->AdditionalClientWorkerExtraArgs)
	{
		Settings->ServerWorkerExtraArgs = FString();
		Settings->ClientWorkerExtraArgs = FString();
		Settings->AdditionalServerWorkerExtraArgs = FString();
		Settings->AdditionalClientWorkerExtraArgs = FString();
	}

	~FScopedBlankWorkerArgSettings()
	{
		Settings->ServerWorkerExtraArgs = SavedServerArgs;
		Settings->ClientWorkerExtraArgs = SavedClientArgs;
		Settings->AdditionalServerWorkerExtraArgs = SavedAdditionalServerArgs;
		Settings->AdditionalClientWorkerExtraArgs = SavedAdditionalClientArgs;
	}

	UE_NONCOPYABLE(FScopedBlankWorkerArgSettings);

	UModularTestFrameworkProjectSettings* const Settings;

private:
	const FString SavedServerArgs;
	const FString SavedClientArgs;
	const FString SavedAdditionalServerArgs;
	const FString SavedAdditionalClientArgs;
};

void UMTFWorkerCmdline_ProjectArgsAndVisibleClient::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	// The hidden client line below can't be built in a process that already runs with a visible client.
	if (IsVisibleClientRequestedForTest())
	{
		MarkSkipped(TEXT("the host runs with -MTF.E2E.VisibleClient or -MTF.E2E.VisibleClientArgs"));
		return;
	}

	const FScopedBlankWorkerArgSettings ScopedSettings;
	UModularTestFrameworkProjectSettings* const Settings = ScopedSettings.Settings;

	const FGuid SessionGuid = FGuid::NewDeterministicGuid(TEXT("MTFSelfTest.WorkerCmdline"));

	const FString EmptyServerLine = BuildPreSpawnServerCmdlineForTest(SessionGuid);
	const FString EmptyClientLine = BuildPreSpawnClientCmdlineForTest(0, SessionGuid);
	TEST_ASSERT_FALSE(TEXT("empty settings add no server args"), EmptyServerLine.Contains(TEXT("-MTFSelfTest")));
	TEST_ASSERT_FALSE(TEXT("empty settings add no client args"), EmptyClientLine.Contains(TEXT("-MTFSelfTest")));

	// The settings are padded with blanks; the builder keeps the blanks between them, so the lines are compared with blank runs collapsed
	Settings->ServerWorkerExtraArgs = TEXT(" -MTFSelfTestServerProject ");
	Settings->ClientWorkerExtraArgs = TEXT("  -MTFSelfTestClientProject ");
	Settings->AdditionalServerWorkerExtraArgs = TEXT("  -MTFSelfTestServerAdditional  ");
	Settings->AdditionalClientWorkerExtraArgs = TEXT(" -MTFSelfTestClientAdditional ");

	const FString ServerLine = CollapseBlanks(BuildPreSpawnServerCmdlineForTest(SessionGuid));
	const FString ClientLine = CollapseBlanks(BuildPreSpawnClientCmdlineForTest(0, SessionGuid));

	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the additional server args come right before the project server args, server line: %ls"), *ServerLine), ServerLine.Contains(TEXT("-MTFSelfTestServerAdditional -MTFSelfTestServerProject")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the additional client args come right before the project client args, client line: %ls"), *ClientLine), ClientLine.Contains(TEXT("-MTFSelfTestClientAdditional -MTFSelfTestClientProject")));
	TEST_ASSERT_TRUE(TEXT("the server line carries the project args ahead of the common args"), ServerLine.Find(TEXT("-MTFSelfTestServerProject")) < ServerLine.Find(TEXT("-NoTimeouts")));
	TEST_ASSERT_TRUE(TEXT("the client line carries the project args ahead of the common args"), ClientLine.Find(TEXT("-MTFSelfTestClientProject")) < ClientLine.Find(TEXT("-NoTimeouts")));
	TEST_ASSERT_FALSE(TEXT("client args stay off the server line"), ServerLine.Contains(TEXT("-MTFSelfTestClient")));
	TEST_ASSERT_FALSE(TEXT("server args stay off the client line"), ClientLine.Contains(TEXT("-MTFSelfTestServer")));

	// A host run with -MTF.E2E.PrewarmRenderingClients=0 (on a host that can render) launches client 0 with -RenderOffScreen instead
	FString HostRenderingClients;
	const bool bClient0MayRender = FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.PrewarmRenderingClients="), HostRenderingClients);
	if (!bClient0MayRender)
	{
		TEST_ASSERT_TRUE(TEXT("a hidden client runs with the null RHI"), ClientLine.Contains(TEXT("-NullRHI")));
	}
	TEST_ASSERT_TRUE(TEXT("a hidden server runs with the null RHI"), ServerLine.Contains(TEXT("-NullRHI")));

	FString VisibleServerLine;
	FString VisibleClientLine;
	{
		const FMTFScopedCommandLine VisibleClientArgs(TEXT("-MTF.E2E.VisibleClientArgs=\"-MTFSelfTestVisibleFirst -MTFSelfTestVisibleSecond=1\""));
		VisibleServerLine = CollapseBlanks(BuildPreSpawnServerCmdlineForTest(SessionGuid));
		VisibleClientLine = CollapseBlanks(BuildPreSpawnClientCmdlineForTest(0, SessionGuid));
	}

	TEST_ASSERT_TRUE(TEXT("the visible client args are on the client line"), VisibleClientLine.Contains(TEXT("-MTFSelfTestVisibleFirst -MTFSelfTestVisibleSecond=1")));
	TEST_ASSERT_TRUE(TEXT("the visible client args come ahead of the additional client args"), VisibleClientLine.Find(TEXT("-MTFSelfTestVisibleSecond=1")) < VisibleClientLine.Find(TEXT("-MTFSelfTestClientAdditional")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the additional client args stay right before the project client args, visible client line: %ls"), *VisibleClientLine), VisibleClientLine.Contains(TEXT("-MTFSelfTestClientAdditional -MTFSelfTestClientProject")));
	TEST_ASSERT_FALSE(TEXT("a visible client drops the null RHI"), VisibleClientLine.Contains(TEXT("-NullRHI")));
	TEST_ASSERT_TRUE(TEXT("a visible client still gets the common args"), VisibleClientLine.Contains(TEXT("-NoTimeouts")));
	TEST_ASSERT_FALSE(TEXT("the visible client args stay off the server line"), VisibleServerLine.Contains(TEXT("-MTFSelfTestVisible")));
	TEST_ASSERT_TRUE(TEXT("the server stays on the null RHI with a visible client"), VisibleServerLine.Contains(TEXT("-NullRHI")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the server args are unchanged by a visible client, visible server line: %ls"), *VisibleServerLine), VisibleServerLine.Contains(TEXT("-MTFSelfTestServerAdditional -MTFSelfTestServerProject")));
#endif
}

void UMTFWorkerCmdline_ForwardedMessagingArgs::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	const FGuid SessionGuid = FGuid::NewDeterministicGuid(TEXT("MTFSelfTest.WorkerCmdline.MessagingArgs"));
	const FString Multicast = TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST=\"239.255.42.7:6677\"");

	TEST_ASSERT_EQUAL_STRING(TEXT("no multicast arg forwards nothing"), BuildForwardedMessagingArgsForTest(TEXT("-messaging -NullRHI")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("an unquoted multicast arg is forwarded quoted"), BuildForwardedMessagingArgsForTest(TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST=239.255.42.7:6677")), TEXT(" ") + Multicast);
	TEST_ASSERT_EQUAL_STRING(TEXT("a quoted multicast arg is forwarded as is"), BuildForwardedMessagingArgsForTest(TEXT("-foo ") + Multicast + TEXT(" -bar")), TEXT(" ") + Multicast);
	TEST_ASSERT_EQUAL_STRING(TEXT("an empty multicast arg forwards nothing"), BuildForwardedMessagingArgsForTest(TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST= -bar")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("the first multicast arg wins, as it does for the engine"), BuildForwardedMessagingArgsForTest(TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST=239.255.1.1:1111 -UDPMESSAGING_TRANSPORT_MULTICAST=239.255.2.2:2222")), TEXT(" -UDPMESSAGING_TRANSPORT_MULTICAST=\"239.255.1.1:1111\""));
	TEST_ASSERT_EQUAL_STRING(TEXT("a unicast arg alone forwards nothing"), BuildForwardedMessagingArgsForTest(TEXT("-UDPMESSAGING_TRANSPORT_UNICAST=127.0.0.1:0")), FString());

	TEST_ASSERT_EQUAL_STRING(TEXT("-MTF.E2E.ForwardMessagingArgs=0 turns forwarding off"), BuildForwardedMessagingArgsForTest(TEXT("-MTF.E2E.ForwardMessagingArgs=0 ") + Multicast), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("-MTF.E2E.ForwardMessagingArgs=false turns forwarding off"), BuildForwardedMessagingArgsForTest(TEXT("-MTF.E2E.ForwardMessagingArgs=false ") + Multicast), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("-MTF.E2E.ForwardMessagingArgs=1 keeps forwarding"), BuildForwardedMessagingArgsForTest(TEXT("-MTF.E2E.ForwardMessagingArgs=1 ") + Multicast), TEXT(" ") + Multicast);

	// The host command line may already carry the arg (first occurrence wins), so the worker lines are checked against what the helper says for the line the process runs with.
	{
		const FMTFScopedCommandLine HostArgs(Multicast);
		const FString Expected = BuildForwardedMessagingArgsForTest(FCommandLine::Get());
		TEST_ASSERT_FALSE(TEXT("the host line yields a forwarded arg"), Expected.IsEmpty());

		const FString ServerLine = BuildPreSpawnServerCmdlineForTest(SessionGuid);
		const FString ClientLine = BuildPreSpawnClientCmdlineForTest(0, SessionGuid);
		const FString CommonLine = BuildCommonWorkerArgsForTest(SessionGuid, TEXT("Server"));

		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the prewarm server line carries the multicast arg, line: %ls"), *ServerLine), ServerLine.Contains(Expected));
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the prewarm client line carries the multicast arg, line: %ls"), *ClientLine), ClientLine.Contains(Expected));
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the direct launch args carry the multicast arg, args: %ls"), *CommonLine), CommonLine.Contains(Expected));
		TEST_ASSERT_TRUE(TEXT("the multicast arg sits next to -messaging on the prewarm line"), ServerLine.Contains(TEXT("-messaging") + Expected));
		TEST_ASSERT_TRUE(TEXT("the multicast arg sits next to -messaging on the direct launch args"), CommonLine.Contains(TEXT("-messaging") + Expected));
	}

	// With the kill switch the worker lines match a host that never had the arg: no multicast arg at all, unless the process itself carries one that the first-occurrence rule keeps.
	{
		const FMTFScopedCommandLine HostArgs(Multicast);
		const FMTFScopedCommandLine KillSwitch(TEXT("-MTF.E2E.ForwardMessagingArgs=0"));
		if (BuildForwardedMessagingArgsForTest(FCommandLine::Get()).IsEmpty())
		{
			TEST_ASSERT_FALSE(TEXT("forwarding off keeps the multicast arg off the prewarm server line"), BuildPreSpawnServerCmdlineForTest(SessionGuid).Contains(TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST")));
			TEST_ASSERT_FALSE(TEXT("forwarding off keeps the multicast arg off the direct launch args"), BuildCommonWorkerArgsForTest(SessionGuid, TEXT("Server")).Contains(TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST")));
		}
		else
		{
			MarkSkipped(TEXT("the host runs with -MTF.E2E.ForwardMessagingArgs=1 or its own first occurrence"));
		}
	}
#endif
}

void UMTFWorkerCmdline_FrameCapArgs::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	// Five invalid values below, one warning each
	AddExpectedMessage(TEXT("isn't a number from 1 to 1000"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5, /*bIsRegex=*/ false);

	TEST_ASSERT_EQUAL_STRING(TEXT("a whole cap sets t.MaxFPS"), BuildWorkerFrameCapArgsForTest(TEXT("30")), TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=30"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a fractional cap keeps its fraction"), BuildWorkerFrameCapArgsForTest(TEXT("29.5")), TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=29.5"));
	TEST_ASSERT_EQUAL_STRING(TEXT("1 is the lowest cap"), BuildWorkerFrameCapArgsForTest(TEXT("1")), TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=1"));
	TEST_ASSERT_EQUAL_STRING(TEXT("1000 is the highest cap"), BuildWorkerFrameCapArgsForTest(TEXT("1000")), TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=1000"));
	TEST_ASSERT_EQUAL_STRING(TEXT("0 means no cap and adds nothing"), BuildWorkerFrameCapArgsForTest(TEXT("0")), FString());

	TEST_ASSERT_EQUAL_STRING(TEXT("text adds nothing"), BuildWorkerFrameCapArgsForTest(TEXT("abc")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("an empty value adds nothing"), BuildWorkerFrameCapArgsForTest(FString()), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("a negative cap adds nothing"), BuildWorkerFrameCapArgsForTest(TEXT("-5")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("a cap under 1 adds nothing"), BuildWorkerFrameCapArgsForTest(TEXT("0.5")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("a cap over 1000 adds nothing"), BuildWorkerFrameCapArgsForTest(TEXT("5000")), FString());
#endif
}

void UMTFWorkerCmdline_NetEmulationArgs::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	// Four bad settings below, one warning each
	AddExpectedMessage(TEXT("isn't a PktName=Number setting"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5, /*bIsRegex=*/ false);

	TEST_ASSERT_EQUAL_STRING(TEXT("each setting becomes an engine arg"), BuildWorkerNetEmulationArgsForTest(TEXT("PktLag=100 PktLoss=5")), TEXT(" -PktLag=100 -PktLoss=5"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a leading dash is accepted"), BuildWorkerNetEmulationArgsForTest(TEXT("-PktLag=50")), TEXT(" -PktLag=50"));
	TEST_ASSERT_EQUAL_STRING(TEXT("tabs and runs of blanks separate settings"), BuildWorkerNetEmulationArgsForTest(TEXT("PktLag=1 \t  PktDup=2")), TEXT(" -PktLag=1 -PktDup=2"));
	TEST_ASSERT_EQUAL_STRING(TEXT("an empty value adds nothing"), BuildWorkerNetEmulationArgsForTest(FString()), FString());

	TEST_ASSERT_EQUAL_STRING(TEXT("a setting outside Pkt*, one without a value, one without '=' and one with a quote are skipped; the valid one stays"), BuildWorkerNetEmulationArgsForTest(TEXT("PktLag=100 Foo=1 PktLoss= PktBad Pkt\"x=1")), TEXT(" -PktLag=100"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a non-numeric value is skipped; the numeric one stays"), BuildWorkerNetEmulationArgsForTest(TEXT("PktLag=abc PktLoss=5")), TEXT(" -PktLoss=5"));
#endif
}

void UMTFWorkerCmdline_WorkerEmulationRoles::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	// The checks below need a host line without these args: a first occurrence on it would win over the ones added here.
	if (HostCommandLineHasWorkerEmulationArgs())
	{
		MarkSkipped(TEXT("the host runs with a -MTF.E2E.<Role>WorkerFrameCap, -MTF.E2E.<Role>WorkerNetEmulation or -MTF.E2E.WorkerEmulationArgs arg"));
		return;
	}

	const FString ServerFrameCap = TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=30");
	const FString ClientFrameCap = TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=60");
	const FString BothRoles = TEXT("-MTF.E2E.ServerWorkerFrameCap=30 -MTF.E2E.ClientWorkerFrameCap=60 -MTF.E2E.ServerWorkerNetEmulation=\"PktLag=10\" -MTF.E2E.ClientWorkerNetEmulation=\"PktLag=120 PktLoss=3\"");

	TEST_ASSERT_EQUAL_STRING(TEXT("no emulation arg adds nothing for the server"), BuildWorkerEmulationArgsForTest(/*bServer=*/ true, TEXT("-messaging -NullRHI")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("no emulation arg adds nothing for a client"), BuildWorkerEmulationArgsForTest(/*bServer=*/ false, TEXT("-messaging -NullRHI")), FString());

	TEST_ASSERT_EQUAL_STRING(TEXT("the server gets its own frame cap and net emulation"), BuildWorkerEmulationArgsForTest(/*bServer=*/ true, BothRoles), ServerFrameCap + TEXT(" -PktLag=10"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a client gets its own frame cap and net emulation"), BuildWorkerEmulationArgsForTest(/*bServer=*/ false, BothRoles), ClientFrameCap + TEXT(" -PktLag=120 -PktLoss=3"));

	TEST_ASSERT_EQUAL_STRING(TEXT("a client-only frame cap leaves the server alone"), BuildWorkerEmulationArgsForTest(/*bServer=*/ true, TEXT("-MTF.E2E.ClientWorkerFrameCap=60")), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("a client-only frame cap reaches a client"), BuildWorkerEmulationArgsForTest(/*bServer=*/ false, TEXT("-MTF.E2E.ClientWorkerFrameCap=60")), ClientFrameCap);
	TEST_ASSERT_EQUAL_STRING(TEXT("a server-only net emulation leaves a client alone"), BuildWorkerEmulationArgsForTest(/*bServer=*/ false, TEXT("-MTF.E2E.ServerWorkerNetEmulation=\"PktLag=10\"")), FString());

	TEST_ASSERT_EQUAL_STRING(TEXT("-MTF.E2E.WorkerEmulationArgs=0 turns the server args off"), BuildWorkerEmulationArgsForTest(/*bServer=*/ true, TEXT("-MTF.E2E.WorkerEmulationArgs=0 ") + BothRoles), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("-MTF.E2E.WorkerEmulationArgs=0 turns the client args off"), BuildWorkerEmulationArgsForTest(/*bServer=*/ false, TEXT("-MTF.E2E.WorkerEmulationArgs=0 ") + BothRoles), FString());
	TEST_ASSERT_EQUAL_STRING(TEXT("-MTF.E2E.WorkerEmulationArgs=1 keeps the args"), BuildWorkerEmulationArgsForTest(/*bServer=*/ true, TEXT("-MTF.E2E.WorkerEmulationArgs=1 ") + BothRoles), ServerFrameCap + TEXT(" -PktLag=10"));

	const FGuid SessionGuid = FGuid::NewDeterministicGuid(TEXT("MTFSelfTest.WorkerCmdline.Emulation"));
	{
		const FMTFScopedCommandLine HostArgs(BothRoles);

		const FString PrewarmServerLine = BuildPreSpawnServerCmdlineForTest(SessionGuid);
		const FString PrewarmClientLine = BuildPreSpawnClientCmdlineForTest(0, SessionGuid);
		const FString DirectServerArgs = BuildCommonWorkerArgsForTest(SessionGuid, TEXT("Server"));
		const FString DirectClientArgs = BuildCommonWorkerArgsForTest(SessionGuid, TEXT("Client0"));

		const FString ServerExpected = ServerFrameCap + TEXT(" -PktLag=10");
		const FString ClientExpected = ClientFrameCap + TEXT(" -PktLag=120 -PktLoss=3");

		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the prewarm server line carries the server args, line: %ls"), *PrewarmServerLine), PrewarmServerLine.Contains(ServerExpected));
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the prewarm client line carries the client args, line: %ls"), *PrewarmClientLine), PrewarmClientLine.Contains(ClientExpected));
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the direct server args carry the server args, args: %ls"), *DirectServerArgs), DirectServerArgs.Contains(ServerExpected));
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("the direct client args carry the client args, args: %ls"), *DirectClientArgs), DirectClientArgs.Contains(ClientExpected));

		TEST_ASSERT_FALSE(TEXT("the client args stay off the prewarm server line"), PrewarmServerLine.Contains(TEXT("PktLag=120")) || PrewarmServerLine.Contains(TEXT("t.MaxFPS=60")));
		TEST_ASSERT_FALSE(TEXT("the server args stay off the prewarm client line"), PrewarmClientLine.Contains(TEXT("PktLag=10 ")) || PrewarmClientLine.Contains(TEXT("t.MaxFPS=30")));
		TEST_ASSERT_FALSE(TEXT("the client args stay off the direct server args"), DirectServerArgs.Contains(TEXT("PktLag=120")) || DirectServerArgs.Contains(TEXT("t.MaxFPS=60")));
		TEST_ASSERT_FALSE(TEXT("the server args stay off the direct client args"), DirectClientArgs.Contains(TEXT("PktLag=10 ")) || DirectClientArgs.Contains(TEXT("t.MaxFPS=30")));
	}

	// Inert by default: lines built without the args carry none
	TEST_ASSERT_FALSE(TEXT("the prewarm server line has no frame cap by default"), BuildPreSpawnServerCmdlineForTest(SessionGuid).Contains(TEXT("t.MaxFPS")));
	TEST_ASSERT_FALSE(TEXT("the direct client args have no net emulation by default"), BuildCommonWorkerArgsForTest(SessionGuid, TEXT("Client0")).Contains(TEXT("-Pkt")));

	{
		const FMTFScopedCommandLine KillSwitch(TEXT("-MTF.E2E.WorkerEmulationArgs=0 ") + BothRoles);
		TEST_ASSERT_FALSE(TEXT("the kill switch keeps the frame cap off the prewarm server line"), BuildPreSpawnServerCmdlineForTest(SessionGuid).Contains(TEXT("t.MaxFPS")));
		TEST_ASSERT_FALSE(TEXT("the kill switch keeps the net emulation off the direct client args"), BuildCommonWorkerArgsForTest(SessionGuid, TEXT("Client0")).Contains(TEXT("-Pkt")));
	}
#endif
}

// A host that launches cooked workers builds cooked lines for every role, so the project-binary checks below don't apply
static bool HostRunsCookedWorkers()
{
	const FString HostLine = FCommandLine::Get();
	return HostLine.Contains(TEXT("MTF.E2E.CookedServerExe=")) || HostLine.Contains(TEXT("MTF.E2E.CookedClientExe="));
}

void UMTFWorkerCmdline_BuildServerCmdline::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	if (HostRunsCookedWorkers())
	{
		MarkSkipped(TEXT("the host runs with -MTF.E2E.CookedServerExe or -MTF.E2E.CookedClientExe"));
		return;
	}

	const FScopedBlankWorkerArgSettings ScopedSettings;
	ScopedSettings.Settings->ServerWorkerExtraArgs = TEXT("-MTFSelfTestServerProject");

	const FGuid SessionGuid = FGuid::NewDeterministicGuid(TEXT("MTFSelfTest.WorkerCmdline.Server"));
	FWorkerLaunchSpecForTest Spec;
	Spec.Map = TEXT("/Game/MTFSelfTestMap");

	const FString Line = CollapseBlanks(BuildServerCmdlineForTest(SessionGuid, Spec, FString()));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the server line boots the declared map as a listen server, line: %ls"), *Line), Line.Contains(TEXT("/Game/MTFSelfTestMap?listen?Game=")));
	TEST_ASSERT_TRUE(TEXT("the server line starts from the project file"), Line.StartsWith(TEXT("\"")));
	TEST_ASSERT_TRUE(TEXT("the server line runs the project as a dedicated server and keeps the project args next to it"), Line.Contains(TEXT("-server -AsyncLoadingThread -MTFSelfTestServerProject")));
	TEST_ASSERT_TRUE(TEXT("the server line carries the session guid"), Line.Contains(TEXT("-MTF.E2EWorker=") + SessionGuid.ToString(EGuidFormats::Digits)));
	TEST_ASSERT_TRUE(TEXT("the server line carries the common args"), Line.Contains(TEXT("-NoTimeouts")));
	TEST_ASSERT_FALSE(TEXT("a direct launch does not wait for a config"), Line.Contains(TEXT("-MTF.E2EWorker.WaitForConfig")));
	TEST_ASSERT_TRUE(TEXT("the server line stops the online stack by default"), Line.Contains(TEXT("-nomcp")));
	TEST_ASSERT_TRUE(TEXT("a hidden server runs with the null RHI"), Line.Contains(TEXT("-NullRHI")));

	const FString ExtraLine = CollapseBlanks(BuildServerCmdlineForTest(SessionGuid, Spec, TEXT("-MTFSelfTestServerExtra")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the caller's args come before the project args, line: %ls"), *ExtraLine), ExtraLine.Contains(TEXT("-server -AsyncLoadingThread -MTFSelfTestServerExtra -MTFSelfTestServerProject")));

	FWorkerLaunchSpecForTest OnlineSpec = Spec;
	OnlineSpec.bOnlineServices = true;
	TEST_ASSERT_FALSE(TEXT("online services keep the online stack"), BuildServerCmdlineForTest(SessionGuid, OnlineSpec, FString()).Contains(TEXT("-nomcp")));

	FWorkerLaunchSpecForTest RenderingSpec = Spec;
	RenderingSpec.bRendering = true;
	const FString RenderingLine = BuildServerCmdlineForTest(SessionGuid, RenderingSpec, FString());
	TEST_ASSERT_TRUE(TEXT("a rendering server runs with exactly one of -RenderOffScreen and the null RHI"), RenderingLine.Contains(TEXT("-RenderOffScreen")) != RenderingLine.Contains(TEXT("-NullRHI")));

	FWorkerLaunchSpecForTest ExternalSpec = Spec;
	ExternalSpec.bExternalSession = true;
	const FString ExternalLine = BuildServerCmdlineForTest(SessionGuid, ExternalSpec, FString());
	TEST_ASSERT_FALSE(TEXT("an external session boots without a map"), ExternalLine.Contains(TEXT("?listen?Game=")) || ExternalLine.Contains(TEXT("/Game/MTFSelfTestMap")));
	TEST_ASSERT_TRUE(TEXT("an external session still runs as a dedicated server"), ExternalLine.Contains(TEXT("-server -AsyncLoadingThread")));

	FWorkerLaunchSpecForTest CookedSpec = Spec;
	CookedSpec.WorkerExecutable = TEXT("C:/MTFSelfTest/Server.exe");
	CookedSpec.WorkerBaseDir = TEXT("C:/MTFSelfTest/Base");
	const FString CookedLine = CollapseBlanks(BuildServerCmdlineForTest(SessionGuid, CookedSpec, FString()));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("a cooked server keeps a single process and mounts the base dir, line: %ls"), *CookedLine), CookedLine.Contains(TEXT("-NoFakeForking -basedir=\"C:/MTFSelfTest/Base\" -MTFSelfTestServerProject")));
	TEST_ASSERT_FALSE(TEXT("a cooked server line has no project file"), CookedLine.StartsWith(TEXT("\"")));
	TEST_ASSERT_FALSE(TEXT("a cooked server line has no -server"), CookedLine.Contains(TEXT(" -server "), ESearchCase::CaseSensitive));

	const FString CookedExtraLine = CollapseBlanks(BuildServerCmdlineForTest(SessionGuid, CookedSpec, TEXT("-MTFSelfTestServerExtra")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("a cooked server line starts with the caller's args, line: %ls"), *CookedExtraLine), CookedExtraLine.StartsWith(TEXT("-MTFSelfTestServerExtra ")));
#endif
}

void UMTFWorkerCmdline_BuildClientCmdline::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	if (HostRunsCookedWorkers() || IsVisibleClientRequestedForTest())
	{
		MarkSkipped(TEXT("the host runs with a cooked worker exe, -MTF.E2E.VisibleClient or -MTF.E2E.VisibleClientArgs"));
		return;
	}

	const FScopedBlankWorkerArgSettings ScopedSettings;
	ScopedSettings.Settings->ClientWorkerExtraArgs = TEXT("-MTFSelfTestClientProject");

	const FGuid SessionGuid = FGuid::NewDeterministicGuid(TEXT("MTFSelfTest.WorkerCmdline.Client"));
	FWorkerLaunchSpecForTest Spec;
	Spec.Map = TEXT("/Game/MTFSelfTestMap");

	const FString Line = CollapseBlanks(BuildClientCmdlineForTest(2, SessionGuid, Spec, FString()));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the client line boots the declared map, line: %ls"), *Line), Line.Contains(TEXT("/Game/MTFSelfTestMap?Game=")));
	TEST_ASSERT_TRUE(TEXT("the client line starts from the project file"), Line.StartsWith(TEXT("\"")));
	TEST_ASSERT_TRUE(TEXT("the client line runs the project as a game with its index and keeps the project args next to it"), Line.Contains(TEXT("-game -MTF.E2EWorker.Index=2 -MTFSelfTestClientProject")));
	TEST_ASSERT_TRUE(TEXT("the client line carries the session guid"), Line.Contains(TEXT("-MTF.E2EWorker=") + SessionGuid.ToString(EGuidFormats::Digits)));
	TEST_ASSERT_FALSE(TEXT("a direct launch does not wait for a config"), Line.Contains(TEXT("-MTF.E2EWorker.WaitForConfig")));
	TEST_ASSERT_TRUE(TEXT("a hidden client runs with the null RHI"), Line.Contains(TEXT("-NullRHI")));

	const FString ExtraLine = CollapseBlanks(BuildClientCmdlineForTest(2, SessionGuid, Spec, TEXT("-MTFSelfTestClientExtra")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the caller's args come before the project args, line: %ls"), *ExtraLine), ExtraLine.Contains(TEXT("-game -MTF.E2EWorker.Index=2 -MTFSelfTestClientExtra -MTFSelfTestClientProject")));

	FWorkerLaunchSpecForTest OnlineSpec = Spec;
	OnlineSpec.bOnlineServices = true;
	TEST_ASSERT_FALSE(TEXT("online services keep the online stack"), BuildClientCmdlineForTest(2, SessionGuid, OnlineSpec, FString()).Contains(TEXT("-nomcp")));

	FWorkerLaunchSpecForTest RenderingSpec = Spec;
	RenderingSpec.bRendering = true;
	const FString RenderingLine = BuildClientCmdlineForTest(2, SessionGuid, RenderingSpec, FString());
	TEST_ASSERT_TRUE(TEXT("a rendering client runs with exactly one of -RenderOffScreen and the null RHI"), RenderingLine.Contains(TEXT("-RenderOffScreen")) != RenderingLine.Contains(TEXT("-NullRHI")));

	FWorkerLaunchSpecForTest ExternalSpec = Spec;
	ExternalSpec.bExternalSession = true;
	const FString ExternalLine = BuildClientCmdlineForTest(2, SessionGuid, ExternalSpec, FString());
	TEST_ASSERT_FALSE(TEXT("an external session boots the default flow without a map"), ExternalLine.Contains(TEXT("?Game=")) || ExternalLine.Contains(TEXT("/Game/MTFSelfTestMap")));
	TEST_ASSERT_TRUE(TEXT("an external session still runs as a game with its index"), ExternalLine.Contains(TEXT("-game -MTF.E2EWorker.Index=2")));

	FWorkerLaunchSpecForTest CookedSpec = Spec;
	CookedSpec.WorkerExecutable = TEXT("C:/MTFSelfTest/Client.exe");
	CookedSpec.WorkerBaseDir = TEXT("C:/MTFSelfTest/Base");
	const FString CookedLine = CollapseBlanks(BuildClientCmdlineForTest(2, SessionGuid, CookedSpec, TEXT("-MTFSelfTestClientExtra")));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("a cooked client mounts the base dir, then the caller's and project args, line: %ls"), *CookedLine), CookedLine.Contains(TEXT("-MTF.E2EWorker.Index=2 -basedir=\"C:/MTFSelfTest/Base\" -MTFSelfTestClientExtra -MTFSelfTestClientProject")));
	TEST_ASSERT_FALSE(TEXT("a cooked client line has no project file"), CookedLine.StartsWith(TEXT("\"")));
	TEST_ASSERT_FALSE(TEXT("a cooked client line has no -game"), CookedLine.Contains(TEXT(" -game "), ESearchCase::CaseSensitive));

	FString VisibleLine;
	FString VisibleServerLine;
	{
		const FMTFScopedCommandLine VisibleClientArgs(TEXT("-MTF.E2E.VisibleClientArgs=\"-MTFSelfTestVisible\""));
		VisibleLine = CollapseBlanks(BuildClientCmdlineForTest(2, SessionGuid, Spec, TEXT("-MTFSelfTestClientExtra")));
		VisibleServerLine = CollapseBlanks(BuildServerCmdlineForTest(SessionGuid, Spec, FString()));
	}

	TEST_ASSERT_TRUE(*FString::Printf(TEXT("the visible client args come before the caller's args, line: %ls"), *VisibleLine), VisibleLine.Contains(TEXT("-MTFSelfTestVisible -MTFSelfTestClientExtra -MTFSelfTestClientProject")));
	TEST_ASSERT_FALSE(TEXT("a visible client drops the null RHI"), VisibleLine.Contains(TEXT("-NullRHI")));
	TEST_ASSERT_FALSE(TEXT("the visible client args stay off the server line"), VisibleServerLine.Contains(TEXT("-MTFSelfTestVisible")));
#endif
}

void UMTFWorkerCmdline_BuildOnDemandClientCmdline::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	if (HostRunsCookedWorkers() || IsVisibleClientRequestedForTest())
	{
		MarkSkipped(TEXT("the host runs with a cooked worker exe, -MTF.E2E.VisibleClient or -MTF.E2E.VisibleClientArgs"));
		return;
	}

	const FScopedBlankWorkerArgSettings ScopedSettings;
	ScopedSettings.Settings->ClientWorkerExtraArgs = TEXT("-MTFSelfTestClientProject");

	const FGuid SessionGuid = FGuid::NewDeterministicGuid(TEXT("MTFSelfTest.WorkerCmdline.OnDemand"));

	const FString Line = CollapseBlanks(BuildOnDemandClientCmdlineForTest(3, SessionGuid));
	TEST_ASSERT_TRUE(*FString::Printf(TEXT("an on-demand client boots the framework default map, line: %ls"), *Line), Line.Contains(FString(GetFrameworkDefaultMap()) + TEXT("?Game=")));
	TEST_ASSERT_TRUE(TEXT("an on-demand client runs the project as a game with its index and keeps the project args next to it"), Line.Contains(TEXT("-game -MTF.E2EWorker.Index=3 -MTFSelfTestClientProject")));
	TEST_ASSERT_TRUE(TEXT("an on-demand client waits for its config"), Line.Contains(TEXT("-MTF.E2EWorker.WaitForConfig")));
	TEST_ASSERT_TRUE(TEXT("an on-demand client allows checksum drift"), Line.Contains(TEXT("-MTF.E2E.AllowChecksumDrift")));
	TEST_ASSERT_TRUE(TEXT("an on-demand client carries the session guid"), Line.Contains(TEXT("-MTF.E2EWorker=") + SessionGuid.ToString(EGuidFormats::Digits)));
	TEST_ASSERT_TRUE(TEXT("a hidden on-demand client runs with the null RHI"), Line.Contains(TEXT("-NullRHI")));

	FString VisibleLine;
	{
		const FMTFScopedCommandLine VisibleClientArgs(TEXT("-MTF.E2E.VisibleClientArgs=\"-MTFSelfTestVisible\""));
		VisibleLine = CollapseBlanks(BuildOnDemandClientCmdlineForTest(3, SessionGuid));
	}

	TEST_ASSERT_TRUE(*FString::Printf(TEXT("a visible on-demand client keeps its window args before the project args, line: %ls"), *VisibleLine), VisibleLine.Contains(TEXT("-MTFSelfTestVisible -MTFSelfTestClientProject")));
	TEST_ASSERT_FALSE(TEXT("a visible on-demand client drops the null RHI"), VisibleLine.Contains(TEXT("-NullRHI")));
#endif
}

void UMTFWorkerCmdline_ParseFrameCap::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	TEST_ASSERT_EQUAL_FLOAT(TEXT("a comma-joined -ini: list gives the cap before the comma"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:t.MaxFPS=30,[SystemSettings]:r.VSync=0")), 30.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a line with a cap gives the cap"), ParseWorkerFrameCapForTest(TEXT("-game -ini:Engine:[SystemSettings]:t.MaxFPS=30 -NullRHI")), 30.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a fractional cap keeps its fraction"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:t.MaxFPS=29.5")), 29.5f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the last cap wins, as in the config"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:t.MaxFPS=60 -x -ini:Engine:[SystemSettings]:t.MaxFPS=30")), 30.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a line without a cap gives 0"), ParseWorkerFrameCapForTest(TEXT("-game -NullRHI")), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("an empty line gives 0"), ParseWorkerFrameCapForTest(FString()), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("another -ini: setting gives 0"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:r.VSync=0")), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("t.MaxFPS outside an -ini: arg gives 0"), ParseWorkerFrameCapForTest(TEXT("-ExecCmds=\"t.MaxFPS 30\" -t.MaxFPS=30")), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("text gives 0"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:t.MaxFPS=abc")), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("0 gives 0"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:t.MaxFPS=0")), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a cap over 1000 gives 0"), ParseWorkerFrameCapForTest(TEXT("-ini:Engine:[SystemSettings]:t.MaxFPS=5000")), 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a line built by the launch strategy parses back"), ParseWorkerFrameCapForTest(BuildWorkerEmulationArgsForTest(/*bServer=*/ false, TEXT("-MTF.E2E.ClientWorkerFrameCap=45"))), 45.0f);
#endif
}

void UMTFWorkerCmdline_Suite_ClientFrameCap::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient();
	Builder.RequireBackend(EMTFBackend::MultiProcess);
}

FString UMTFWorkerCmdline_Suite_ClientFrameCap::GetExtraClientCmdlineArgs_Implementation(int32 ClientIndex) const
{
#if !UE_BUILD_SHIPPING
	return UE::MTF::E2E::BuildWorkerFrameCapArgsForTest(TEXT("30"));
#else
	return FString();
#endif
}

bool UMTFWorkerCmdline_Suite_ClientFrameCap::ShouldRunByDefault_Implementation() const
{
	return false;
}

TSubclassOf<UModularTestSuite> UMTFWorkerCmdline_E2E_ClientFrameCapHolds::GetTestSuite_Implementation() const
{
	return UMTFWorkerCmdline_Suite_ClientFrameCap::StaticClass();
}

FString UMTFWorkerCmdline_E2E_ClientFrameCapHolds::GetTags_Implementation() const
{
	return TEXT("[Slow]");
}

bool UMTFWorkerCmdline_E2E_ClientFrameCapHolds::ShouldRunByDefault_Implementation() const
{
	return false;
}

void UMTFWorkerCmdline_E2E_ClientFrameCapHolds::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	// A few seconds of frames, so the settings applies of startup are behind the worker
	const double StartSeconds = FPlatformTime::Seconds();
	TEST_REQUIRE_TRUE(TEXT("a few seconds pass"), Env->TickUntil(TEXT("a few seconds pass"), [StartSeconds]() { return (FPlatformTime::Seconds() - StartSeconds) > 3.0; }));

	const float MaxFPS = Client->RunInline(MTF_OP(TEXT("ReadClientMaxFPS")),
		[](UWorld* World) -> float
		{
			const IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
			return (CVar != nullptr) ? CVar->GetFloat() : -1.0f;
		});
	const float SettingsLimit = Client->RunInline(MTF_OP(TEXT("ReadClientFrameRateLimit")),
		[](UWorld* World) -> float
		{
			const UGameUserSettings* const UserSettings = (GEngine != nullptr) ? GEngine->GetGameUserSettings() : nullptr;
			return (UserSettings != nullptr) ? UserSettings->GetFrameRateLimit() : -1.0f;
		});

	TEST_ASSERT_EQUAL_FLOAT(TEXT("the client's t.MaxFPS is the cap"), MaxFPS, 30.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the client's game user settings frame rate limit is the cap"), SettingsLimit, 30.0f);
#else
	MarkSkipped(TEXT("the launch seams are not built in shipping"));
#endif
}
