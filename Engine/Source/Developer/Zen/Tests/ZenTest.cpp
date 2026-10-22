// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"

#if WITH_EDITORONLY_DATA
#include "Experimental/ZenServerInterface.h"
#include "ZenVerbCommand.h"
#include "ZenServerHttp.h"
#include "Misc/Guid.h"
#include "Serialization/CompactBinaryValidation.h"
#include "Algo/Count.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Containers/ArrayView.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include <atomic>

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include <winsvc.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if PLATFORM_UNIX || PLATFORM_MAC
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#endif

#if PLATFORM_MAC
#include <crt_externs.h>
#endif

namespace UE
{

// Verb logs distinguish starting a registration from reinstalling it.
class FZenServiceLogCapture : public FOutputDevice
{
public:
	FZenServiceLogCapture() { GLog->AddOutputDevice(this); }
	~FZenServiceLogCapture() { GLog->RemoveOutputDevice(this); }

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category == TEXT("LogZenServiceInstance"))
		{
			FScopeLock Lock(&LinesLock);
			Lines.Add(V);
		}
	}

	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

	bool Contains(const TCHAR* Text)
	{
		FScopeLock Lock(&LinesLock);
		return Lines.ContainsByPredicate([Text](const FString& Line) { return Line.Contains(Text); });
	}

	SIZE_T Count(const TCHAR* Text)
	{
		FScopeLock Lock(&LinesLock);
		return Algo::CountIf(Lines, [Text](const FString& Line) { return Line.Contains(Text); });
	}

private:
	FCriticalSection LinesLock;
	TArray<FString>	 Lines;
};

// Use another thread because Windows named mutexes are recursive for their owner.
class FLockHeldElsewhere
{
public:
	explicit FLockHeldElsewhere(const TCHAR* Name)
	{
		Holder = Async(EAsyncExecution::Thread, [this, LockName = FString(Name)]() {
			FSystemWideCriticalSection Lock(*LockName, FTimespan::FromSeconds(5));
			bHolding = Lock.IsValid();
			bAttempted = true;
			while (!bRelease)
			{
				FPlatformProcess::Sleep(0.05f);
			}
		});
		while (!bAttempted)
		{
			FPlatformProcess::Sleep(0.05f);
		}
	}
	~FLockHeldElsewhere() { Release(); }

	bool IsHolding() const { return bHolding; }
	void Release()
	{
		bRelease = true;
		Holder.Wait();
	}

private:
	std::atomic<bool> bAttempted{false};
	std::atomic<bool> bHolding{false};
	std::atomic<bool> bRelease{false};
	TFuture<void>	  Holder;
};

// A migration test on a machine with a zen system service installed would uninstall it.
static bool IsZenSystemServiceInstalled()
{
	const FString UtilityPath = FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zen"), EBuildConfiguration::Development));
	int32		  ReturnCode  = -1;
	FString		  Output;
	FString		  Errors;
	return !FPlatformProcess::ExecProcess(*UtilityPath, TEXT("service status"), &ReturnCode, &Output, &Errors) || !(Output + Errors).Contains(TEXT("is not installed"));
}

static uint32 GetDataDirHolderPid(const FString& InDataPath)
{
	uint32 Pid = 0;
	return Zen::TryGetLocalServiceProcessId(*InDataPath, Pid) ? Pid : 0;
}

static Zen::FServiceSettings MakeAutoLaunchSettings(
	const FString& InDataPath, const FString& InExtraArgs, uint16 InDesiredPort, Zen::FServiceAutoLaunchSettings::EInstallMode InInstallMode)
{
	Zen::FServiceSettings Settings;
	Zen::FServiceAutoLaunchSettings& AutoLaunchSettings = Settings.SettingsVariant.Get<Zen::FServiceAutoLaunchSettings>();
	AutoLaunchSettings.DataPath	   = InDataPath;
	AutoLaunchSettings.ExtraArgs   = InExtraArgs;
	AutoLaunchSettings.DesiredPort = InDesiredPort;
	AutoLaunchSettings.InstallMode = InInstallMode;
	return Settings;
}

TEST_CASE("Zen::VerbResults", "[Zen]")
{
	using namespace UE::Zen;

	auto ParseUp = [](TFunctionRef<void(FCbWriter&)> WriteFields) -> FZenUpResult
	{
		FCbWriter Writer;
		Writer.BeginObject();
		WriteFields(Writer);
		Writer.EndObject();
		return ParseZenUpResult(Writer.Save().AsObject());
	};

	SECTION("The service block of a zen up result")
	{
		const FZenUpResult Starting = ParseUp([](FCbWriter& Writer) {
			Writer.AddString(UTF8TEXTVIEW("outcome"), UTF8TEXTVIEW("starting"));
			Writer.BeginObject(UTF8TEXTVIEW("service"));
			Writer.AddBool(UTF8TEXTVIEW("installed"), true);
			Writer.AddBool(UTF8TEXTVIEW("running"), false);
			Writer.AddString(UTF8TEXTVIEW("state"), UTF8TEXTVIEW("Starting"));
			Writer.AddString(UTF8TEXTVIEW("command_line"), UTF8TEXTVIEW("--port 8558 --data-dir D:/Zen"));
			Writer.AddInteger(UTF8TEXTVIEW("port"), 8558);
			Writer.EndObject();
		});
		REQUIRE(Starting.Service.IsSet());
		CHECK(Starting.Service->bInstalled);
		CHECK(Starting.Service->bStarting);
		CHECK(Starting.Service->Port == 8558);
		CHECK(Starting.Service->CommandLine == TEXT("--port 8558 --data-dir D:/Zen"));
		CHECK(!Starting.bServiceStarted);

		const FZenUpResult NotInstalled = ParseUp([](FCbWriter& Writer) {
			Writer.BeginObject(UTF8TEXTVIEW("service"));
			Writer.AddBool(UTF8TEXTVIEW("installed"), false);
			Writer.AddBool(UTF8TEXTVIEW("running"), false);
			Writer.EndObject();
		});
		REQUIRE(NotInstalled.Service.IsSet());
		CHECK(!NotInstalled.Service->bInstalled);

		// A query error is unknown, never "not installed".
		const FZenUpResult QueryFailed = ParseUp([](FCbWriter& Writer) {
			Writer.BeginObject(UTF8TEXTVIEW("service"));
			Writer.AddString(UTF8TEXTVIEW("query_error"), UTF8TEXTVIEW("Systemd is not running"));
			Writer.EndObject();
		});
		CHECK(!QueryFailed.Service.IsSet());

		const FZenUpResult NoBlock = ParseUp([](FCbWriter& Writer) { Writer.AddString(UTF8TEXTVIEW("outcome"), UTF8TEXTVIEW("started")); });
		CHECK(!NoBlock.Service.IsSet());
	}

	SECTION("Service-mode error and start fields of a zen up result")
	{
		const FZenUpResult Started = ParseUp([](FCbWriter& Writer) {
			Writer.AddString(UTF8TEXTVIEW("outcome"), UTF8TEXTVIEW("already-running"));
			Writer.AddBool(UTF8TEXTVIEW("service_started"), true);
		});
		CHECK(Started.bServiceStarted);
		CHECK(Started.ServiceError.IsEmpty());

		const FZenUpResult Refused = ParseUp([](FCbWriter& Writer) {
			Writer.AddString(UTF8TEXTVIEW("outcome"), UTF8TEXTVIEW("service-not-running"));
			Writer.AddString(UTF8TEXTVIEW("service_error"), UTF8TEXTVIEW("Service is Stopped and could not be started: refused"));
		});
		CHECK(!Refused.bServiceStarted);
		CHECK(Refused.ServiceError == TEXT("Service is Stopped and could not be started: refused"));
	}

	SECTION("Service command line arguments are case-sensitive")
	{
		CHECK(!IsSameServiceCommandLine(TEXT("--data-dir /Zen/Data"), TEXT("--data-dir /zen/data")));
		CHECK(!IsSameServiceCommandLine(TEXT("--mode Example"), TEXT("--mode example")));
	}

	SECTION("Service command lines compare by argument, empty arguments included")
	{
		CHECK(IsSameServiceCommandLine(TEXT("--http  asio "), TEXT("--http asio")));
		CHECK(IsSameServiceCommandLine(TEXT("--http \"asio\""), TEXT("--http asio")));
		CHECK(IsSameServiceCommandLine(TEXT("--data-dir \"C:/Zen Data\""), TEXT("--data-dir \"C:/Zen Data\"")));
		CHECK(IsSameServiceCommandLine(TEXT("--a \"\" \"\""), TEXT("--a \"\" \"\"")));
		CHECK(IsSameServiceCommandLine(TEXT(""), TEXT("   ")));

		CHECK(!IsSameServiceCommandLine(TEXT("--example \"\" --port 8558"), TEXT("--example \"\" --port 9558")));
		CHECK(!IsSameServiceCommandLine(TEXT("--a \"\""), TEXT("--a")));
		CHECK(!IsSameServiceCommandLine(TEXT("--a \"\" \"\""), TEXT("--a \"\"")));
		CHECK(!IsSameServiceCommandLine(TEXT("\"\""), TEXT("")));
	}

	SECTION("A passthrough path is quoted, and refused when it holds a double quote")
	{
		FZenVerbCommand Quoted(TEXTVIEW("up"), EZenCrashHandler::Disabled);
		Quoted.PassthroughPathOption(TEXTVIEW("--data-dir"), TEXTVIEW("C:/Zen Data/"));
		CHECK(Quoted.GetInvalidPath().IsEmpty());
#if PLATFORM_WINDOWS
		CHECK(Quoted.ToString() == TEXT("--no-sentry up -- --data-dir \"C:/Zen Data\""));
#else
		CHECK(Quoted.ToString() == TEXT("--no-sentry up -- --data-dir \"C:/Zen Data/\""));

		// Unix/Mac trailing backslashes are filename characters.
		FZenVerbCommand Backslashes(TEXTVIEW("up"), EZenCrashHandler::Disabled);
		Backslashes.PassthroughPathOption(TEXTVIEW("--data-dir"), TEXTVIEW("/tmp/zen\\data\\"));
		CHECK(Backslashes.GetInvalidPath().IsEmpty());
		CHECK(Backslashes.ToString() == TEXT("--no-sentry up -- --data-dir \"/tmp/zen\\data\\\""));
#endif

		FZenVerbCommand Broken(TEXTVIEW("up"), EZenCrashHandler::Disabled);
		Broken.PassthroughPathOption(TEXTVIEW("--data-dir"), TEXTVIEW("C:/Zen \"Data"));
		CHECK(!Broken.GetInvalidPath().IsEmpty());
	}

	SECTION("An unresolved TCP endpoint names no server and keeps its port in the URL")
	{
		const FZenServiceEndpoint Unresolved(TEXTVIEW("[::1]"), 0);
		CHECK(!Unresolved.IsResolved());
		CHECK(Unresolved.GetURL() == TEXT("http://[::1]:0"));
		CHECK(FZenServiceEndpoint(TEXTVIEW("localhost"), 8558).IsResolved());
		CHECK(FZenServiceEndpoint(TEXTVIEW("/tmp/zen.sock"), 0).IsResolved());
	}

	SECTION("A service up without a result is starting on exit 42 and abandoned when zen was aborted")
	{
		FZenVerbOutcome Outcome;
		CHECK(!InterpretZenUpServiceOutcome(Outcome).IsStarting());
		Outcome.bCompleted = true;
		Outcome.ReturnCode = ToZenExitCode(EZenExitCode::GenericError);
		CHECK(!InterpretZenUpServiceOutcome(Outcome).IsStarting());
		Outcome.ReturnCode = ToZenExitCode(EZenExitCode::InTransition);
		CHECK(InterpretZenUpServiceOutcome(Outcome).IsStarting());
		CHECK(!InterpretZenUpServiceOutcome(Outcome).bWaitAbandoned);
		Outcome.bCompleted = false;
		Outcome.bAbandoned = true;
		const FZenUpResult Abandoned = InterpretZenUpServiceOutcome(Outcome);
		CHECK(Abandoned.bWaitAbandoned);
		CHECK(!Abandoned.IsStarting());
	}
}

TEST_CASE("Zen::LifecycleLocks", "[Zen]")
{
	using namespace UE::Zen;
	const TCHAR* LockName = TEXT("ZenLifecycleLockTest");
	SECTION("Free lock is acquired before exit or module shutdown")
	{
		CHECK(AcquireLifecycleLockForTesting(LockName, 0.1, [] { return true; }, [] { return true; }) == ELifecycleLockOutcome::Acquired);
	}
	SECTION("Held lock expires without diagnosing its cause")
	{
		FLockHeldElsewhere Holder(LockName);
		REQUIRE(Holder.IsHolding());
		const double Start = FPlatformTime::Seconds();
		CHECK(AcquireLifecycleLockForTesting(LockName, 0.1, [] { return false; }, [] { return false; }) == ELifecycleLockOutcome::WaitExpired);
		CHECK(FPlatformTime::Seconds() - Start < 1.0);
	}
	SECTION("Shutdown escape requires a failed acquisition")
	{
		FLockHeldElsewhere Holder(LockName);
		REQUIRE(Holder.IsHolding());
		CHECK(AcquireLifecycleLockForTesting(LockName, 0.01, [] { return true; }, [] { return false; }) == ELifecycleLockOutcome::EngineExit);
		CHECK(AcquireLifecycleLockForTesting(LockName, 0.01, [] { return false; }, [] { return true; }) == ELifecycleLockOutcome::CallerGaveUp);
	}
	SECTION("Stop and delete have no side effects on lock expiry")
	{
		const FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::EngineSavedDir() / TEXT("ZenLockExpiryTest"));
		const FString FilePath = DataPath / TEXT("retained.txt");
		REQUIRE(FFileHelper::SaveStringToFile(TEXT("retained"), *FilePath));
		ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*DataPath, false, true); };
		const bool bWasStopped = WasLocalServiceExplicitlyStopped(*DataPath);
		FLockHeldElsewhere Holder(TEXT("ZenServerLaunch"));
		REQUIRE(Holder.IsHolding());
		SetLifecycleLockBudgetForTesting(0.1);
		ON_SCOPE_EXIT { SetLifecycleLockBudgetForTesting({}); };
		CHECK(!StopLocalServiceExplicitly(*DataPath));
		CHECK(WasLocalServiceExplicitlyStopped(*DataPath) == bWasStopped);
		CHECK(!StopLocalServiceAndDeleteData(*DataPath));
		CHECK(IFileManager::Get().FileExists(*FilePath));
	}
}

TEST_CASE("Zen::ServiceReadinessWait", "[Zen]")
{
	using namespace UE::Zen;
	ON_SCOPE_EXIT { SetServiceUpInvocationForTesting({}); };
	auto Starting = []()
	{
		FZenUpResult Up;
		Up.Outcome = TEXT("starting");
		Up.Service.Emplace();
		Up.Service->bInstalled = true;
		Up.Service->Executable = TEXT("test/zenserver");
		Up.Service->CommandLine = TEXT("--data-dir test");
		return Up;
	};
	SECTION("Started evidence survives ready polling, but not a new wait")
	{
		int32 Calls = 0;
		SetServiceUpInvocationForTesting([&](const FZenVerbCommand& Command)
		{
			CHECK(Command.GetBudgetSeconds() == (Calls == 0 ? 310.0 : 25.0));
			CHECK(Command.ToString().Contains(TEXT("--allow-elevation")) == (Calls == 0));
			FZenUpResult Up = Starting();
			Up.bServiceStarted = Calls++ == 0;
			if (Calls > 1)
			{
				Up.Outcome = TEXT("already-running");
				Up.Port	   = 8559;
			}
			return Up;
		}, 0.1, 0.01);
		CHECK(RunZenUpServiceForTesting(true, [] { return false; }).bServiceStarted);
		CHECK(!RunZenUpServiceForTesting(false, [] { return false; }).bServiceStarted);
	}
	SECTION("Persistent starting is paced and bounded")
	{
		int32 Calls = 0;
		SetServiceUpInvocationForTesting([&](const FZenVerbCommand& Command)
		{
			++Calls;
			CHECK(Command.GetBudgetSeconds() == 25.0);
			return Starting();
		}, 0.05, 0.02);
		const double Start = FPlatformTime::Seconds();
		CHECK(RunZenUpServiceForTesting(false, [] { return false; }).IsStarting());
		CHECK(Calls >= 1);
		CHECK(Calls <= 3);
		CHECK(FPlatformTime::Seconds() - Start < 0.5);
	}
	SECTION("Give-up preserves the last starting result")
	{
		bool bGiveUp = false;
		SetServiceUpInvocationForTesting([&](const FZenVerbCommand&)
		{
			bGiveUp = true;
			return Starting();
		}, 0.1, 0.02);
		const FZenUpResult Up = RunZenUpServiceForTesting(false, [&] { return bGiveUp; });
		CHECK(Up.IsStarting());
		CHECK(Up.bWaitAbandoned);
	}
	SECTION("Registration change invalidates started evidence")
	{
		int32 Calls = 0;
		SetServiceUpInvocationForTesting([&](const FZenVerbCommand&)
		{
			FZenUpResult Up = Starting();
			Up.bServiceStarted = Calls++ == 0;
			if (Calls > 1)
			{
				Up.Service->CommandLine = TEXT("--data-dir other");
				Up.Outcome				= TEXT("already-running");
			}
			return Up;
		}, 0.1, 0.01);
		CHECK(!RunZenUpServiceForTesting(false, [] { return false; }).bServiceStarted);
	}
	SECTION("Starting does not bypass a pending security restart")
	{
		FZenUpResult Up = Starting();
		CHECK(IsCurrentRegistrationStartingForTesting(Up, false, false, Up.Service->CommandLine));
		CHECK(!IsCurrentRegistrationStartingForTesting(Up, false, true, Up.Service->CommandLine));
		Up.bServiceStarted = true;
		CHECK(IsCurrentRegistrationStartingForTesting(Up, false, true, Up.Service->CommandLine));
		CHECK(!IsCurrentRegistrationStartingForTesting(Up, true, true, Up.Service->CommandLine));
		CHECK(!IsCurrentRegistrationStartingForTesting(Up, false, true, TEXT("--data-dir other")));
	}

	SECTION("Missing executable cannot prove a security restart")
	{
		SetServiceUpInvocationForTesting([&](const FZenVerbCommand&)
		{
			FZenUpResult Up = Starting();
			Up.Service->Executable.Empty();
			Up.bServiceStarted = true;
			Up.Outcome = TEXT("already-running");
			return Up;
		});
		CHECK(!RunZenUpServiceForTesting(false, [] { return false; }).bServiceStarted);
	}

	SECTION("A server of another directory on the service port ends the wait")
	{
		ON_SCOPE_EXIT { SetServicePortQueryForTesting({}); };
		int32 Calls = 0;
		SetServiceUpInvocationForTesting([&](const FZenVerbCommand&)
		{
			++Calls;
			FZenUpResult Up = Starting();
			Up.Service->Port = 8558;
			return Up;
		}, 0.1, 0.02);
		FZenInstance Holder;
		Holder.Pid		 = 4321;
		Holder.SessionId = FCbObjectId::NewObjectId();
		int32 PortQueries = 0;
		SetServicePortQueryForTesting([&](uint16 Port, FZenInstance& OutHolder)
		{
			++PortQueries;
			CHECK(Port == 8558);
			OutHolder = Holder;
			return EZenPortQuery::Found;
		});

		// The wait reports the holder rather than watching a registration that cannot bind.
		Holder.DataPath = TEXT("SomeOtherDataDir");
		FZenUpResult Up = RunZenUpServiceForTesting(false, [] { return false; });
		REQUIRE(Up.ServicePortHolder.IsSet());
		CHECK(Up.ServicePortHolder->Pid == 4321);
		CHECK(Up.ServicePortHolder->SessionId == Holder.SessionId);
		CHECK(Calls == 1);

		// The service's own server, and a holder of no known directory, leave the wait to its budget.
		for (const TCHAR* DataPath : {TEXT("ZenServiceWaitTest"), TEXT("")})
		{
			Holder.DataPath = DataPath;
			Calls			= 0;
			PortQueries		= 0;
			Up				= RunZenUpServiceForTesting(false, [] { return false; });
			CHECK(!Up.ServicePortHolder.IsSet());
			CHECK(Up.IsStarting());
			CHECK(PortQueries == Calls);
		}
	}
}

TEST_CASE("Zen::IdentityPublication", "[Zen]")
{
	using namespace UE::Zen;
	FZenServiceHealthState Health;
	const uint64 Old = Health.BeginIdentityProbe();
	const uint64 New = Health.BeginIdentityProbe();
	CHECK(!Health.PublishIdentity(New, EZenIdentityVerdict::Different));
	CHECK(!Health.PublishIdentity(Old, EZenIdentityVerdict::Same));
	CHECK(Health.IsWrongServer());
	CHECK(!Health.PublishIdentity(Health.BeginIdentityProbe(), EZenIdentityVerdict::Unverified));
	CHECK(Health.GetIdentityVerdict() == EZenIdentityVerdict::Unverified);
	CHECK(Health.IsWrongServer());
	CHECK(Health.PublishIdentity(Health.BeginIdentityProbe(), EZenIdentityVerdict::Same));
	CHECK(!Health.IsWrongServer());
	const uint64 StaleSuccess = Health.BeginIdentityProbe();
	CHECK(!Health.PublishIdentity(Health.BeginIdentityProbe(), EZenIdentityVerdict::Unverified));
	CHECK(!Health.PublishIdentity(StaleSuccess, EZenIdentityVerdict::Same));
	CHECK(!Health.IsWrongServer());
}

TEST_CASE("Zen::IdentityTransportFailure", "[Zen]")
{
	using namespace UE::Zen;
	FZenServiceHealthState Health;
	CHECK(Health.HandleIdentityTransportFailure(0));
	CHECK(Health.GetIdentityVerdict() == EZenIdentityVerdict::Unknown);
	REQUIRE(Health.PublishIdentity(Health.BeginIdentityProbe(), EZenIdentityVerdict::Same));
	const uint64 Validated = Health.IdentitySnapshot.load();
	Health.LastIdentityProbeCycles.store(100);
	CHECK(Health.HandleIdentityTransportFailure(100));
	CHECK(Health.LastIdentityProbeCycles.load() == 0);
	CHECK(Health.IdentitySnapshot.load() == Validated);
	Health.LastIdentityProbeCycles.store(200);
	CHECK(Health.HandleIdentityTransportFailure(100));
	CHECK(Health.LastIdentityProbeCycles.load() == 200);
	CHECK(Health.HandleIdentityTransportFailure(0));
	CHECK(Health.LastIdentityProbeCycles.load() == 200);
	CHECK(!Health.PublishIdentity(Health.BeginIdentityProbe(), EZenIdentityVerdict::Different));
	CHECK(!Health.HandleIdentityTransportFailure(200));
	CHECK(Health.IsWrongServer());
	CHECK(Health.GetIdentityVerdict() == EZenIdentityVerdict::Different);
	CHECK(!Health.PublishIdentity(Health.BeginIdentityProbe(), EZenIdentityVerdict::Unverified));
	CHECK(!Health.HandleIdentityTransportFailure(0));
	CHECK(Health.GetIdentityVerdict() == EZenIdentityVerdict::Unverified);
	CHECK(Health.IsWrongServer());
}

TEST_CASE("Zen::DataDirIdentityStates", "[Zen]")
{
	using namespace UE::Zen;
	FLocalServiceStatus Holder;
	CHECK(InterpretZenDataDirIdentity(Holder, 8559) == EZenIdentityVerdict::Different);
	Holder.bDataDirInUse = true;
	Holder.bReady = true;
	Holder.Pid = 123;
	Holder.Port = 8559;
	CHECK(InterpretZenDataDirIdentity(Holder, 8559) == EZenIdentityVerdict::Same);
	CHECK(InterpretZenDataDirIdentity(Holder, 8560) == EZenIdentityVerdict::Different);
	for (bool* Unknown : { &Holder.bQueryFailed, &Holder.bLockUnreadable, &Holder.bStarting })
	{
		*Unknown = true;
		CHECK(InterpretZenDataDirIdentity(Holder, 8559) == EZenIdentityVerdict::Unverified);
		CHECK(InterpretZenDataDirIdentity(Holder, 8560) == EZenIdentityVerdict::Unverified);
		*Unknown = false;
	}
	Holder.bReady = false;
	CHECK(InterpretZenDataDirIdentity(Holder, 8559) == EZenIdentityVerdict::Unverified);
	Holder.bReady = true;
	Holder.Pid = 0;
	CHECK(InterpretZenDataDirIdentity(Holder, 8559) == EZenIdentityVerdict::Unverified);
	Holder.Pid = 123;
	Holder.Port = 0;
	CHECK(InterpretZenDataDirIdentity(Holder, 8559) == EZenIdentityVerdict::Unverified);
}

TEST_CASE("Zen::PortQueryStates", "[Zen]")
{
	using namespace UE::Zen;
	FZenInstance Instance;
	FZenStatusReport Report;
	CHECK(InterpretZenPortQuery(Report, false, Instance) == EZenPortQuery::QueryFailed);
	CHECK(InterpretZenPortQuery(Report, true, Instance) == EZenPortQuery::Absent);
	Report.StateError = TEXT("state unavailable");
	CHECK(InterpretZenPortQuery(Report, true, Instance) == EZenPortQuery::QueryFailed);
	// zen's answer on a machine where no server has registered.
	Report.StateError = TEXT("no zen state table found");
	CHECK(InterpretZenPortQuery(Report, true, Instance) == EZenPortQuery::Absent);
	Report.StateError.Reset();
	Report.Instances.Add(FZenInstance{.Pid = 123, .Port = 0, .bReady = false});
	CHECK(InterpretZenPortQuery(Report, true, Instance) == EZenPortQuery::Found);
	CHECK(Instance.Pid == 123);
	Report.Instances[0].Pid = 0;
	CHECK(InterpretZenPortQuery(Report, true, Instance) == EZenPortQuery::QueryFailed);
}

TEST_CASE("Zen::ShutdownSlices", "[Zen]")
{
	using namespace UE::Zen;
	ON_SCOPE_EXIT
	{
		SetZenDownSliceForTesting({});
		SetShutdownBudgetsForTesting({}, {});
	};
	const FString	  DataPath = FPaths::ConvertRelativePathToFull(FPaths::EngineSavedDir() / TEXT("ZenShutdownSliceTest"));
	const FCbObjectId Session  = FCbObjectId::NewObjectId();
	const FString	  SessionOption = FString::Printf(TEXT("--session-id %s"), *WriteToString<32>(Session));
	auto			  HolderResult	= [&Session](bool bWithSession, FUtf8StringView State = {})
	{
		FCbWriter Writer;
		Writer.BeginObject();
		if (bWithSession)
		{
			Writer.AddInteger(UTF8TEXTVIEW("pid"), 123);
			Writer.AddObjectId(UTF8TEXTVIEW("session_id"), Session);
		}
		if (!State.IsEmpty())
		{
			Writer.AddString(UTF8TEXTVIEW("state"), State);
		}
		Writer.EndObject();
		return Writer.Save().AsObject();
	};
	TArray<FString> Commands;
	SECTION("A draining holder is re-addressed by session and not forced before the ceiling")
	{
		SetShutdownBudgetsForTesting(0.01, 60.0);
		SetZenDownSliceForTesting([&Commands, &HolderResult](const FZenVerbCommand& Command, FCbObject& Result) {
			Commands.Add(Command.ToString());
			if (Commands.Num() == 1)
			{
				Result = HolderResult(true);
			}
			return Commands.Num() < 3 ? EZenStopOutcome::StillRunning : EZenStopOutcome::Stopped;
		});
		CHECK(StopLocalService(*DataPath));
		REQUIRE(Commands.Num() == 3);
		CHECK(!Commands[0].Contains(TEXT("--session-id")));
		CHECK(Commands[1].Contains(SessionOption));
		CHECK(Commands[2].Contains(SessionOption));
		for (const FString& Command : Commands)
		{
			CHECK(!Command.Contains(TEXT("--force")));
		}
	}
	SECTION("Past the ceiling a draining or unacknowledged holder is forced by session")
	{
		for (const FUtf8StringView State : {UTF8TEXTVIEW("shutdown"), UTF8TEXTVIEW("running"), UTF8TEXTVIEW("")})
		{
			Commands.Reset();
			SetShutdownBudgetsForTesting(0.01, 0.05);
			SetZenDownSliceForTesting([&Commands, &HolderResult, State](const FZenVerbCommand& Command, FCbObject& Result) {
				Commands.Add(Command.ToString());
				if (Commands.Num() == 1)
				{
					Result = HolderResult(true, State);
					FPlatformProcess::Sleep(0.1f);
					return EZenStopOutcome::StillRunning;
				}
				return EZenStopOutcome::Stopped;
			});
			CHECK(StopLocalService(*DataPath));
			REQUIRE(Commands.Num() == 2);
			CHECK(!Commands[0].Contains(TEXT("--force")));
			CHECK(Commands[1].Contains(TEXT("--force")));
			CHECK(Commands[1].Contains(SessionOption));
		}
	}
	SECTION("An initializing holder outlives the ceiling and is forced only at the late one")
	{
		SetShutdownBudgetsForTesting(0.01, 0.1);
		SetZenDownSliceForTesting([&Commands, &HolderResult](const FZenVerbCommand& Command, FCbObject& Result) {
			Commands.Add(Command.ToString());
			Result = HolderResult(true, UTF8TEXTVIEW("initializing"));
			FPlatformProcess::Sleep(0.12f);
			return Command.ToString().Contains(TEXT("--force")) ? EZenStopOutcome::Stopped : EZenStopOutcome::StillRunning;
		});
		CHECK(StopLocalService(*DataPath));
		REQUIRE(Commands.Num() == 3);
		CHECK(!Commands[1].Contains(TEXT("--force")));
		CHECK(Commands[2].Contains(TEXT("--force")));
		CHECK(Commands[2].Contains(SessionOption));
	}
	SECTION("A holder without a session is left running rather than re-addressed blind, initializing or not")
	{
		for (const FUtf8StringView State : {UTF8TEXTVIEW(""), UTF8TEXTVIEW("initializing")})
		{
			Commands.Reset();
			SetShutdownBudgetsForTesting(0.01, 60.0);
			SetZenDownSliceForTesting([&Commands, &HolderResult, State](const FZenVerbCommand& Command, FCbObject& Result) {
				Commands.Add(Command.ToString());
				Result = HolderResult(false, State);
				return EZenStopOutcome::StillRunning;
			});
			FZenServiceLogCapture Capture;
			StopLocalService(*DataPath);
			REQUIRE(Commands.Num() == 1);
			CHECK(!Commands[0].Contains(TEXT("--force")));
			CHECK(Capture.Contains(TEXT("identity could not be established")));
		}
	}
	SECTION("A failed slice ends the wait; a free directory is then success without force")
	{
		SetShutdownBudgetsForTesting(0.01, 60.0);
		SetZenDownSliceForTesting([&Commands](const FZenVerbCommand& Command, FCbObject&) {
			Commands.Add(Command.ToString());
			return EZenStopOutcome::Failed;
		});
		CHECK(StopLocalService(*DataPath));
		CHECK(Commands.Num() == 1);
	}
#if PLATFORM_WINDOWS
	SECTION("An unreadable held lock escalates by executable only while no session was addressed")
	{
		// zen reports a lock as held when nobody can open it for delete; malformed content makes it unreadable.
		IFileManager::Get().MakeDirectory(*DataPath, true);
		const FString LockPath = DataPath / TEXT(".lock");
		HANDLE		  LockHandle = CreateFileW(*LockPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		REQUIRE(LockHandle != INVALID_HANDLE_VALUE);
		ON_SCOPE_EXIT
		{
			if (LockHandle != INVALID_HANDLE_VALUE)
			{
				CloseHandle(LockHandle);
			}
			IFileManager::Get().DeleteDirectory(*DataPath, false, true);
		};
		DWORD Written = 0;
		REQUIRE(WriteFile(LockHandle, "xx", 2, &Written, nullptr));
		REQUIRE(FlushFileBuffers(LockHandle));
		SetShutdownBudgetsForTesting(0.01, 60.0);

		SetZenDownSliceForTesting([&Commands, &HolderResult](const FZenVerbCommand& Command, FCbObject& Result) {
			Commands.Add(Command.ToString());
			if (Commands.Num() == 1)
			{
				Result = HolderResult(true);
				return EZenStopOutcome::StillRunning;
			}
			return EZenStopOutcome::Failed;
		});
		{
			FZenServiceLogCapture Capture;
			CHECK(!StopLocalService(*DataPath));
			REQUIRE(Commands.Num() == 2);
			CHECK(Commands[1].Contains(SessionOption));
			CHECK(Capture.Contains(TEXT("could stop a replacement")));
		}

		// An identity resolved by the failing first slice is never named on a command, yet still forbids escalation.
		Commands.Reset();
		SetZenDownSliceForTesting([&Commands, &HolderResult](const FZenVerbCommand& Command, FCbObject& Result) {
			Commands.Add(Command.ToString());
			Result = HolderResult(true);
			return EZenStopOutcome::Failed;
		});
		{
			FZenServiceLogCapture Capture;
			CHECK(!StopLocalService(*DataPath));
			REQUIRE(Commands.Num() == 1);
			CHECK(Capture.Contains(TEXT("could stop a replacement")));
		}

		Commands.Reset();
		// The by-executable shutdown stands in for the holder exiting: it releases the lock.
		SetZenDownSliceForTesting([&Commands, &LockHandle](const FZenVerbCommand& Command, FCbObject&) {
			Commands.Add(Command.ToString());
			if (!Command.ToString().Contains(TEXT("--executable")))
			{
				return EZenStopOutcome::Failed;
			}
			CloseHandle(LockHandle);
			LockHandle = INVALID_HANDLE_VALUE;
			return EZenStopOutcome::Stopped;
		});
		{
			FZenServiceLogCapture Capture;
			CHECK(StopLocalService(*DataPath));
			REQUIRE(Commands.Num() == 2);
			CHECK(!Commands[0].Contains(TEXT("--session-id")));
			CHECK(Commands[1].Contains(TEXT("--executable")));
			CHECK(Capture.Contains(TEXT("Escalating to shut down by executable")));
		}
	}
#endif
}

TEST_CASE("Zen::ZenServerInterface", "[Zen][Basic]")
{
	using namespace UE::Zen;
	uint16 DefaultTestPort = 8559;
	FString DefaultArgs = TEXT("--http asio");
	FString DataPathRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineSavedDir(), "ZenServerInterfaceUnitTest"));
	FString DefaultDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "Default"));
	IFileManager::Get().DeleteDirectory(*DataPathRoot, false, true);

	auto SpawnSleeperProcess = [](uint32& OutPid) -> FProcHandle
	{
#if PLATFORM_WINDOWS
		// Resolve the system volume rather than assuming C:.
		FString SystemRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot"));
		if (SystemRoot.IsEmpty())
		{
			SystemRoot = TEXT("C:\\Windows");
		}
		// Sponsors must outlive the test waits so only deliberate termination triggers shutdown.
		return FPlatformProcess::CreateProc(*FPaths::Combine(SystemRoot, TEXT("System32"), TEXT("PING.EXE")), TEXT("-n 601 127.0.0.1"), true, true, true, &OutPid, 0, nullptr, nullptr);
#else
		return FPlatformProcess::CreateProc(TEXT("/bin/sleep"), TEXT("600"), true, true, true, &OutPid, 0, nullptr, nullptr);
#endif
	};

	auto WaitForLocalServiceStopped = [](const FString& InDataPath, double TimeoutSeconds) -> bool
	{
		const double StartTime = FPlatformTime::Seconds();
		while (FPlatformTime::Seconds() - StartTime < TimeoutSeconds)
		{
			if (!IsLocalServiceDataDirInUse(*InDataPath))
			{
				return true;
			}
			// Status probes spawn processes; shorter sleeps cannot improve this cadence.
			FPlatformProcess::Sleep(0.5f);
		}
		return !IsLocalServiceDataDirInUse(*InDataPath);
	};

	// Report binary overrides: executable-wide cleanup can also reach servers sharing that binary.
	const FString ExternalZenBinaryPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_ZEN_BINARY_PATH"));
	if (!ExternalZenBinaryPath.IsEmpty())
	{
		WARN("UE_ZEN_BINARY_PATH is set; the Zen lifecycle tests will run against '" << TCHAR_TO_UTF8(*ExternalZenBinaryPath) << "' instead of the in-tree binaries");
	}

	Zen::Private::SetLocalInstallPathOverride(*DataPathRoot);
	ON_SCOPE_EXIT
	{
		Zen::Private::SetLocalInstallPathOverride(TEXT(""));
	};
	// Isolate HostAuth writes from the user's settings.
	SetStoredValueSectionForTesting(TEXT("Zen.LowLevelTests"));
	ON_SCOPE_EXIT
	{
		SetStoredValueSectionForTesting(FString());
	};

	SECTION("Basic AutoLaunch and Shutdown (copy)")
	{
		for (int Iteration = 0; Iteration < 2; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DefaultDataPath, DefaultArgs, DefaultTestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(TryGetLocalServicePort(*DefaultDataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);
				CHECK(GetDataDirHolderPid(DefaultDataPath) != 0);

				const FZenLocalServiceState RunningState = QueryLocalServiceState(*DefaultDataPath);
				CHECK(RunningState.bIsInUse);
				CHECK(RunningState.bIsReady);
				CHECK(RunningState.Port == AutoLaunchedPort);

				CHECK(StopLocalService(*DefaultDataPath));
				CHECK(WaitForLocalServiceStopped(DefaultDataPath, 5.0));

				const FZenLocalServiceState StoppedState = QueryLocalServiceState(*DefaultDataPath);
				CHECK(!StoppedState.bIsInUse);
				CHECK(!StoppedState.bIsReady);
				CHECK(StoppedState.Port == 0);
			}
		}
	}

	SECTION("Basic AutoLaunch and Shutdown (link)")
	{
		for (int Iteration = 0; Iteration < 2; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DefaultDataPath, DefaultArgs, DefaultTestPort, FServiceAutoLaunchSettings::EInstallMode::Link);

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(TryGetLocalServicePort(*DefaultDataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);
				CHECK(GetDataDirHolderPid(DefaultDataPath) != 0);
				CHECK(StopLocalService(*DefaultDataPath));
				CHECK(WaitForLocalServiceStopped(DefaultDataPath, 5.0));
			}
		}
	}

	SECTION("Overlapping AutoLaunch and Shutdown (copy)")
	{
		uint32 InitialPid = 0;
		for (int Iteration = 0; Iteration < 3; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DefaultDataPath, DefaultArgs, DefaultTestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(TryGetLocalServicePort(*DefaultDataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = GetDataDirHolderPid(DefaultDataPath);
				CHECK(LockPid != 0);
				if (Iteration == 0)
				{
					InitialPid = LockPid;
				}
				else
				{
					CHECK(LockPid == InitialPid);
				}
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(WaitForLocalServiceStopped(DefaultDataPath, 5.0));
	}

	SECTION("Overlapping AutoLaunch and Shutdown (link)")
	{
		uint32 InitialPid = 0;
		for (int Iteration = 0; Iteration < 3; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DefaultDataPath, DefaultArgs, DefaultTestPort, FServiceAutoLaunchSettings::EInstallMode::Link);

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(TryGetLocalServicePort(*DefaultDataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = GetDataDirHolderPid(DefaultDataPath);
				CHECK(LockPid != 0);
				if (Iteration == 0)
				{
					InitialPid = LockPid;
				}
				else
				{
					CHECK(LockPid == InitialPid);
				}
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(WaitForLocalServiceStopped(DefaultDataPath, 5.0));
	}

	SECTION("Overlapping AutoLaunch and Shutdown With DataPath Shared And Differing Args (copy)")
	{
		uint32 PreviousPid = 0;
		for (int Iteration = 0; Iteration < 4; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(
				DefaultDataPath, *WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds "), (Iteration+1)*1000), DefaultTestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(TryGetLocalServicePort(*DefaultDataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = GetDataDirHolderPid(DefaultDataPath);
				CHECK(LockPid != 0);
				CHECK(LockPid != PreviousPid);
				PreviousPid = LockPid;
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(WaitForLocalServiceStopped(DefaultDataPath, 5.0));
	}

	SECTION("Overlapping AutoLaunch and Shutdown With DataPath Shared And Differing Args (alternating)")
	{
		uint32 PreviousPid = 0;
		for (int Iteration = 0; Iteration < 4; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(
				DefaultDataPath,
				*WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds "), (Iteration + 1) * 1000),
				DefaultTestPort,
				((Iteration & 1) == 0) ? FServiceAutoLaunchSettings::EInstallMode::Copy : FServiceAutoLaunchSettings::EInstallMode::Link);

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(TryGetLocalServicePort(*DefaultDataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = GetDataDirHolderPid(DefaultDataPath);
				CHECK(LockPid != 0);
				CHECK(LockPid != PreviousPid);
				PreviousPid = LockPid;
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(WaitForLocalServiceStopped(DefaultDataPath, 5.0));
	}

	SECTION("Port occupied by a different data path is shut down")
	{
		const uint16 TestPort = DefaultTestPort + 11;
		FString DataPathA = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "PortConflictA"));
		FString DataPathB = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "PortConflictB"));

		// Cleanup must reap A even if the shutdown under test fails.
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPathA))
			{
				StopLocalService(*DataPathA);
			}
		};

		uint32 PidA = 0;
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DataPathA, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
			PidA = GetDataDirHolderPid(DataPathA);
			CHECK(PidA != 0);
		}

		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DataPathB, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

			// The eviction must name A's session from its first request, in the form zen parses.
			FZenServiceLogCapture Capture;
			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			CHECK(Capture.Contains(TEXT(" down --data-dir")));
			CHECK(Capture.Contains(TEXT("--session-id ")));
			CHECK(!Capture.Contains(TEXT("--force")));
			FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
			uint16 DetectedPort = 0;
			CHECK(ZenInstance.IsServiceReady());
			CHECK(TryGetLocalServicePort(*DataPathB, DetectedPort));
			CHECK(DetectedPort == TestPort);
			uint32 PidB = GetDataDirHolderPid(DataPathB);
			CHECK(PidB != 0);
			CHECK(PidB != PidA);
			CHECK(WaitForLocalServiceStopped(DataPathA, 5.0));
		}

		CHECK(StopLocalService(*DataPathB));
		CHECK(WaitForLocalServiceStopped(DataPathB, 5.0));
	}

	SECTION("Effective port falls back when the desired port is taken by a foreign listener")
	{
		const uint16 TestPort = DefaultTestPort + 12;
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "PortFallback"));

		// Missing socket support skips this section; REQUIRE would hide later sibling sections.
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

		auto CreateBlockingSocket = [SocketSubsystem, TestPort](const TCHAR* Ip) -> FSocket*
		{
			TSharedRef<FInternetAddr> Addr = SocketSubsystem->CreateInternetAddr();
			bool bIsValid = false;
			Addr->SetIp(Ip, bIsValid);
			if (!bIsValid)
			{
				return nullptr;
			}
			Addr->SetPort(TestPort);
			FSocket* Socket = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("ZenTestPortBlocker"), Addr->GetProtocolType());
			if (Socket == nullptr)
			{
				return nullptr;
			}
			if (!Socket->Bind(*Addr) || !Socket->Listen(1))
			{
				SocketSubsystem->DestroySocket(Socket);
				return nullptr;
			}
			return Socket;
		};

		// Register cleanup before allocation so partial setup is covered.
		FSocket* BlockerV4 = nullptr;
		FSocket* BlockerV6 = nullptr;
		ON_SCOPE_EXIT
		{
			if (BlockerV4 != nullptr)
			{
				SocketSubsystem->DestroySocket(BlockerV4);
			}
			if (BlockerV6 != nullptr)
			{
				SocketSubsystem->DestroySocket(BlockerV6);
			}
		};

		if (SocketSubsystem != nullptr)
		{
			BlockerV4 = CreateBlockingSocket(TEXT("127.0.0.1"));
			BlockerV6 = CreateBlockingSocket(TEXT("::1"));
		}
		// No early return: it would hide the later sibling sections from Catch2.
		if (BlockerV4 == nullptr || BlockerV6 == nullptr)
		{
			WARN("Unable to block the desired port on both address families, skipping port fallback coverage");
		}
		else
		{
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bLimitProcessLifetime = true;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());
				CHECK(TryGetLocalServicePort(*DataPath, DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);
				CHECK(DetectedPort != 0);
				CHECK(DetectedPort != TestPort);
				FServiceSettings ConnectSettings;
				ConnectSettings.SettingsVariant.Emplace<FServiceConnectSettings>();
				auto& Connect = ConnectSettings.SettingsVariant.Get<FServiceConnectSettings>();
				Connect.HostName = TEXT("localhost");
				Connect.Port = DetectedPort;
				Connect.ExpectedDataPath = DataPath;
				FZenServiceInstance Connected(MoveTemp(ConnectSettings));
				uint32 Owner = FPlatformProcess::GetCurrentProcessId();
				CHECK(Connected.AddSponsorProcessIDs(MakeArrayView(&Owner, 1)));
				FServiceSettings WrongSettings;
				WrongSettings.SettingsVariant.Emplace<FServiceConnectSettings>();
				auto& Wrong = WrongSettings.SettingsVariant.Get<FServiceConnectSettings>();
				Wrong.HostName = TEXT("localhost");
				Wrong.Port = TestPort;
				Wrong.ExpectedDataPath = DataPath;
				FZenServiceInstance WrongEndpoint(MoveTemp(WrongSettings));
				CHECK(!WrongEndpoint.AddSponsorProcessIDs(MakeArrayView(&Owner, 1)));
			}
			CHECK(StopLocalService(*DataPath));
			CHECK(WaitForLocalServiceStopped(DataPath, 5.0));
		}
	}

	SECTION("Sponsor processes control server lifetime")
	{
		const uint16 TestPort = DefaultTestPort + 13;
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "Sponsors"));

		uint32		SponsorPidA = 0;
		uint32		SponsorPidB = 0;
		FProcHandle SponsorProcA;
		FProcHandle SponsorProcB;
		// Cleanup cannot rely on the sponsor-shutdown behavior under test.
		ON_SCOPE_EXIT
		{
			auto ReapSponsor = [](FProcHandle& Proc)
			{
				if (Proc.IsValid())
				{
					if (FPlatformProcess::IsProcRunning(Proc))
					{
						FPlatformProcess::TerminateProc(Proc);
					}
					FPlatformProcess::CloseProc(Proc);
				}
			};
			ReapSponsor(SponsorProcA);
			ReapSponsor(SponsorProcB);
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};

		SponsorProcA = SpawnSleeperProcess(SponsorPidA);
		REQUIRE(SponsorProcA.IsValid());
		SponsorProcB = SpawnSleeperProcess(SponsorPidB);
		REQUIRE(SponsorProcB.IsValid());

		{
			// Disable automatic sponsorship so the sleeper is the sole owner.
			FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(
				DataPath, *WriteToString<128>(DefaultArgs, TEXT(" --owner-pid "), SponsorPidA), TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
			CHECK(ZenInstance.IsServiceReady());
			CHECK(IsLocalServiceDataDirInUse(*DataPath));

			uint32 AdditionalSponsors[] = { SponsorPidB };
			CHECK(ZenInstance.AddSponsorProcessIDs(MakeArrayView(AdditionalSponsors)));
		}

		// The sponsor monitor runs at 1 second cadence with one grace iteration.
		FPlatformProcess::TerminateProc(SponsorProcA);
		FPlatformProcess::WaitForProc(SponsorProcA);
		FPlatformProcess::Sleep(4.0f);
		CHECK(IsLocalServiceDataDirInUse(*DataPath));

		FPlatformProcess::TerminateProc(SponsorProcB);
		FPlatformProcess::WaitForProc(SponsorProcB);
		CHECK(WaitForLocalServiceStopped(DataPath, 20.0));
	}

	SECTION("Reusing a running server registers this process as a sponsor")
	{
		// Shared-context lifetime changes would force relaunch, bypassing the reuse path under test.
		const uint16 TestPort = DefaultTestPort + 15;
		FString		 DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "SponsorOnReuse"));

		uint32		SponsorPid = 0;
		FProcHandle SponsorProc;
		ON_SCOPE_EXIT
		{
			if (SponsorProc.IsValid())
			{
				if (FPlatformProcess::IsProcRunning(SponsorProc))
				{
					FPlatformProcess::TerminateProc(SponsorProc);
				}
				FPlatformProcess::CloseProc(SponsorProc);
			}
			// This process is a sponsor by the end, so nothing else will take the server down.
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};

		SponsorProc = SpawnSleeperProcess(SponsorPid);
		REQUIRE(SponsorProc.IsValid());

		auto MakeSettings = [&](bool bLimitProcessLifetime) -> FServiceSettings
		{
			FServiceSettings Settings = MakeAutoLaunchSettings(
				DataPath, *WriteToString<128>(DefaultArgs, TEXT(" --owner-pid "), SponsorPid), TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			FServiceAutoLaunchSettings& AutoLaunchSettings = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			AutoLaunchSettings.bIsDefaultSharedRunContext = false;
			AutoLaunchSettings.bLimitProcessLifetime	  = bLimitProcessLifetime;
			return Settings;
		};

		uint32 FirstPid = 0;
		{
			FScopeZenService ScopeZenService(MakeSettings(/*bLimitProcessLifetime*/ false));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
			FirstPid = GetDataDirHolderPid(DataPath);
			CHECK(FirstPid != 0);
		}

		{
			FScopeZenService ScopeZenService(MakeSettings(/*bLimitProcessLifetime*/ true));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
			CHECK(GetDataDirHolderPid(DataPath) == FirstPid);
		}

		// After the sleeper exits, only successful self-sponsorship can keep the server alive.
		FPlatformProcess::TerminateProc(SponsorProc);
		FPlatformProcess::WaitForProc(SponsorProc);
		FPlatformProcess::Sleep(4.0f);
		CHECK(IsLocalServiceDataDirInUse(*DataPath));
		CHECK(GetDataDirHolderPid(DataPath) == FirstPid);
	}

	SECTION("A recycled port serving a different data directory fails the health check")
	{
		// Avoid ServiceTestPort; both cases can be selected in one process.
		const uint16 TestPort = DefaultTestPort + 17;
		FString DataPathA = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "HealthSwapA"));
		FString DataPathB = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "HealthSwapB"));

		auto MakeSettings = [&](const FString& InDataPath) -> FServiceSettings
		{
			return MakeAutoLaunchSettings(InDataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
		};

		// Unsponsored servers outlive FScopeZenService and require explicit cleanup.
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPathB))
			{
				StopLocalService(*DataPathB);
			}
			if (IsLocalServiceDataDirInUse(*DataPathA))
			{
				StopLocalService(*DataPathA);
			}
		};

		FScopeZenService ScopeZenServiceA(MakeSettings(DataPathA));
		FZenServiceInstance& ZenInstanceA = ScopeZenServiceA.GetInstance();
		CHECK(ZenInstanceA.IsServiceReady());

		// Require the desired port so connection refusal cannot masquerade as identity rejection.
		uint16 DetectedPortA = 0;
		CHECK(TryGetLocalServicePort(*DataPathA, DetectedPortA));
		CHECK(DetectedPortA == TestPort);

		CHECK(StopLocalService(*DataPathA));
		CHECK(WaitForLocalServiceStopped(DataPathA, 5.0));
		FScopeZenService ScopeZenServiceB(MakeSettings(DataPathB));
		CHECK(ScopeZenServiceB.GetInstance().IsServiceReady());

		// Require the recycled port so the assertions exercise identity, not connection failure.
		uint16 DetectedPortB = 0;
		CHECK(TryGetLocalServicePort(*DataPathB, DetectedPortB));
		CHECK(DetectedPortB == TestPort);

		CHECK(!ZenInstanceA.IsServiceReady());
		CHECK(ZenInstanceA.GetServiceHealth() == EZenServiceHealth::Unresponsive);

		// Connect-existing identity must be checked through stats without a readiness ping.
		{
			FServiceSettings ConnectServiceSettings;
			ConnectServiceSettings.SettingsVariant.Emplace<FServiceConnectSettings>();
			FServiceConnectSettings& ConnectSettings = ConnectServiceSettings.SettingsVariant.Get<FServiceConnectSettings>();
			ConnectSettings.HostName		 = TEXT("localhost");
			ConnectSettings.Port			 = TestPort;
			ConnectSettings.ExpectedDataPath = DataPathA;
			FZenServiceInstance ConnectInstance(MoveTemp(ConnectServiceSettings));

			FZenCacheStats CacheStats;
			const double Deadline = FPlatformTime::Seconds() + 10.0;
			while (ConnectInstance.GetServiceHealth() != EZenServiceHealth::Unresponsive && FPlatformTime::Seconds() < Deadline)
			{
				ConnectInstance.GetCacheStats(CacheStats);
				FPlatformProcess::Sleep(0.1f);
			}
			CHECK(ConnectInstance.GetServiceHealth() == EZenServiceHealth::Unresponsive);
		}

		CHECK(StopLocalService(*DataPathB));
		CHECK(WaitForLocalServiceStopped(DataPathB, 5.0));
	}

	SECTION("EnsureLocalServiceRunning refuses a server serving another data directory")
	{
		const uint16 TestPort  = DefaultTestPort + 19;
		FString		 DataPathA = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "EnsureA"));
		FString		 DataPathB = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "EnsureB"));

		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPathB))
			{
				StopLocalService(*DataPathB);
			}
			if (IsLocalServiceDataDirInUse(*DataPathA))
			{
				StopLocalService(*DataPathA);
			}
		};

		// AutoLaunch alone can populate the run context consumed by this API.
		{
			FScopeZenService ScopeZenServiceA(MakeAutoLaunchSettings(DataPathA, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			CHECK(ScopeZenServiceA.GetInstance().IsServiceReady());
		}

		FZenLocalServiceRunContext RunContext;
		REQUIRE(TryGetLocalServiceRunContext(RunContext));
		REQUIRE(FPaths::IsSamePath(RunContext.GetDataPath(), DataPathA));

		uint16 DetectedPortA = 0;
		CHECK(TryGetLocalServicePort(*DataPathA, DetectedPortA));
		CHECK(DetectedPortA == TestPort);
		uint16 EnsuredPort = 0;
		CHECK(EnsureLocalServiceRunning(RunContext, EnsuredPort));
		CHECK(EnsuredPort == DetectedPortA);

		// Preserve A's recorded context while putting B on its requested port.
		CHECK(StopLocalService(*DataPathA));
		CHECK(WaitForLocalServiceStopped(DataPathA, 5.0));

		FServiceSettings SettingsB = MakeAutoLaunchSettings(DataPathB, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
		SettingsB.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
		FScopeZenService ScopeZenServiceB(MoveTemp(SettingsB));
		CHECK(ScopeZenServiceB.GetInstance().IsServiceReady());

		uint16 DetectedPortB = 0;
		CHECK(TryGetLocalServicePort(*DataPathB, DetectedPortB));
		CHECK(DetectedPortB == TestPort);

		// Refusal must preserve OutPort's fallback seed rather than expose B's directory.
		uint16 Sentinel = 0xBEEF;
		CHECK(!EnsureLocalServiceRunning(RunContext, Sentinel));
		CHECK(Sentinel == 0xBEEF);
	}

	SECTION("A run context recorded with a file as its working directory still ensures")
	{
		// A stored service context can name an executable where zen requires a working directory.
		const uint16 TestPort = DefaultTestPort + 22;
		FString		 DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "LegacyRunContext"));

		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};

		{
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}

		FZenLocalServiceRunContext Recorded;
		REQUIRE(TryGetLocalServiceRunContext(Recorded));
		REQUIRE(FPaths::IsSamePath(Recorded.GetDataPath(), DataPath));
		REQUIRE(IFileManager::Get().FileExists(*Recorded.GetExecutable()));

		const FString ContextPath = FPaths::Combine(DataPathRoot, TEXT("zenserver.runcontext"));
		FString		  ContextJson;
		REQUIRE(FFileHelper::LoadFileToString(ContextJson, *ContextPath));
		const FString RecordedDirectoryField  = FString::Printf(TEXT("\"WorkingDirectory\": %s"), *EscapeJsonString(Recorded.GetWorkingDirectory()));
		const FString LegacyDirectoryField	  = FString::Printf(TEXT("\"WorkingDirectory\": %s"), *EscapeJsonString(Recorded.GetExecutable()));
		REQUIRE(ContextJson.ReplaceInline(*RecordedDirectoryField, *LegacyDirectoryField) == 1);
		REQUIRE(FFileHelper::SaveStringToFile(ContextJson, *ContextPath));

		FZenLocalServiceRunContext Legacy;
		REQUIRE(TryGetLocalServiceRunContext(Legacy));
		CHECK(FPaths::IsSamePath(Legacy.GetWorkingDirectory(), Recorded.GetWorkingDirectory()));

		uint16 EnsuredPort = 0;
		CHECK(EnsureLocalServiceRunning(Legacy, EnsuredPort));
		CHECK(EnsuredPort == TestPort);
	}

#if PLATFORM_WINDOWS
	SECTION("Directory junction spelling is accepted for health, reuse and Ensure")
	{
		const uint16 Port = DefaultTestPort + 27;
		const FString DataPath = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("AliasTarget"));
		const FString AliasPath = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("AliasJunction"));
		FServiceSettings OriginalSettings = MakeAutoLaunchSettings(DataPath, DefaultArgs, Port, FServiceAutoLaunchSettings::EInstallMode::Copy);
		OriginalSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bLimitProcessLifetime = true;
		FScopeZenService Original(MoveTemp(OriginalSettings));
		REQUIRE(Original.GetInstance().IsServiceReady());
		ON_SCOPE_EXIT { StopLocalService(*DataPath); };
		const FString Args = FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""), *AliasPath, *DataPath);
		int32 ExitCode = -1;
		FString Output, Errors;
		REQUIRE(FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *Args, &ExitCode, &Output, &Errors));
		REQUIRE(ExitCode == 0);
		ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*AliasPath, false, false); };
		const uint32 Pid = GetDataDirHolderPid(DataPath);
		REQUIRE(Pid != 0);

		FServiceSettings ConnectSettings;
		ConnectSettings.SettingsVariant.Emplace<FServiceConnectSettings>();
		auto& Connect = ConnectSettings.SettingsVariant.Get<FServiceConnectSettings>();
		Connect.HostName = TEXT("localhost");
		Connect.Port = Port;
		Connect.ExpectedDataPath = AliasPath;
		FZenServiceInstance Connected(MoveTemp(ConnectSettings));
		CHECK(Connected.IsServiceReady());
		uint32 Owner = FPlatformProcess::GetCurrentProcessId();
		CHECK(Connected.AddSponsorProcessIDs(MakeArrayView(&Owner, 1)));

		FServiceSettings AliasSettings = MakeAutoLaunchSettings(AliasPath, DefaultArgs, Port, FServiceAutoLaunchSettings::EInstallMode::Copy);
		AliasSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
		FScopeZenService Reused(MoveTemp(AliasSettings));
		CHECK(Reused.GetInstance().IsServiceReady());
		CHECK(GetDataDirHolderPid(DataPath) == Pid);

		const FString ContextPath = DataPathRoot / TEXT("zenserver.runcontext");
		FString Json;
		REQUIRE(FFileHelper::LoadFileToString(Json, *ContextPath));
		TSharedPtr<FJsonObject> ContextObject;
		REQUIRE(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), ContextObject));
		ContextObject->SetStringField(TEXT("DataPath"), AliasPath);
		FString Arguments = ContextObject->GetStringField(TEXT("CommandlineArguments"));
		FString NativePath = DataPath;
		FString NativeAlias = AliasPath;
		FPaths::MakePlatformFilename(NativePath);
		FPaths::MakePlatformFilename(NativeAlias);
		REQUIRE(Arguments.ReplaceInline(*NativePath, *NativeAlias) == 1);
		ContextObject->SetStringField(TEXT("CommandlineArguments"), Arguments);
		Json.Reset();
		REQUIRE(FJsonSerializer::Serialize(ContextObject.ToSharedRef(), TJsonWriterFactory<>::Create(&Json)));
		REQUIRE(FFileHelper::SaveStringToFile(Json, *ContextPath));
		FZenLocalServiceRunContext Context;
		REQUIRE(TryGetLocalServiceRunContext(Context));
		uint16 EnsuredPort = 0;
		CHECK(EnsureLocalServiceRunning(Context, EnsuredPort));
		CHECK(EnsuredPort == Port);
		CHECK(GetDataDirHolderPid(DataPath) == Pid);
	}
#endif

	SECTION("A non-shared instance refuses another directory without evicting it")
	{
		const uint16 Port = DefaultTestPort + 28;
		const FString DataPath = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("RefusalOwner"));
		const FString OtherPath = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("RefusalOther"));
		FScopeZenService Original(MakeAutoLaunchSettings(DataPath, DefaultArgs, Port, FServiceAutoLaunchSettings::EInstallMode::Copy));
		REQUIRE(Original.GetInstance().IsServiceReady());
		ON_SCOPE_EXIT { StopLocalService(*DataPath); };
		const uint32 Pid = GetDataDirHolderPid(DataPath);
		FServiceSettings Settings = MakeAutoLaunchSettings(OtherPath, DefaultArgs, Port, FServiceAutoLaunchSettings::EInstallMode::Copy);
		Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
		FScopeZenService Refused(MoveTemp(Settings));
		CHECK(!Refused.GetInstance().IsServiceReady());
		CHECK(GetDataDirHolderPid(DataPath) == Pid);
		CHECK(Original.GetInstance().IsServiceReady());
		CHECK(!IsEngineExitRequested());
	}

	SECTION("Explicit-stop markers are keyed by data directory")
	{
		// Writer and reader may spell the same configured directory differently.
		FString DataPathA = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "MarkerA"));
		FString DataPathB = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "MarkerB"));

		CHECK(!WasLocalServiceExplicitlyStopped(*DataPathA));
		CHECK(StopLocalServiceExplicitly(*DataPathA));
		CHECK(WasLocalServiceExplicitlyStopped(*DataPathA));
		CHECK(!WasLocalServiceExplicitlyStopped(*DataPathB));

		FString TrailingSeparator = DataPathA + TEXT("/");
		CHECK(WasLocalServiceExplicitlyStopped(*TrailingSeparator));
#if PLATFORM_WINDOWS
		CHECK(WasLocalServiceExplicitlyStopped(*DataPathA.ToUpper()));
#endif

		// A stop that cannot be recorded is a failed stop: recovery could undo it.
		TArray<FString> Markers;
		IFileManager::Get().FindFiles(Markers, *FPaths::Combine(DataPathRoot, TEXT("*.stopped")), /*Files*/ true, /*Directories*/ false);
		REQUIRE(Markers.Num() == 1);
		const FString MarkerPath = FPaths::Combine(DataPathRoot, Markers[0]);
		REQUIRE(IFileManager::Get().Delete(*MarkerPath));
		REQUIRE(IFileManager::Get().MakeDirectory(*MarkerPath));
		ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*MarkerPath, false, false); };
		CHECK(!StopLocalServiceExplicitly(*DataPathA));
		CHECK(!WasLocalServiceExplicitlyStopped(*DataPathA));
	}

#if PLATFORM_WINDOWS
	SECTION("A marker the launch cannot clear neither blocks the launch nor goes unreported")
	{
		const uint16  Port	   = DefaultTestPort + 29;
		const FString DataPath = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("UnclearableMarker"));
		REQUIRE(StopLocalServiceExplicitly(*DataPath));
		TArray<FString> Markers;
		IFileManager::Get().FindFiles(Markers, *FPaths::Combine(DataPathRoot, TEXT("*.stopped")), /*Files*/ true, /*Directories*/ false);
		REQUIRE(Markers.Num() == 1);
		const FString MarkerPath = FPaths::Combine(DataPathRoot, Markers[0]);
		// An open handle without delete sharing makes the marker undeletable yet still rewritable.
		HANDLE MarkerHandle = CreateFileW(*MarkerPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		REQUIRE(MarkerHandle != INVALID_HANDLE_VALUE);
		ON_SCOPE_EXIT
		{
			StopLocalService(*DataPath);
			CloseHandle(MarkerHandle);
			IFileManager::Get().Delete(*MarkerPath);
		};

		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, Port, FServiceAutoLaunchSettings::EInstallMode::Copy));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Capture.Contains(TEXT("Could not clear the explicit-stop marker")));
		CHECK(WasLocalServiceExplicitlyStopped(*DataPath));

		FZenLocalServiceRunContext RunContext;
		REQUIRE(TryGetLocalServiceRunContext(RunContext));
		REQUIRE(StopLocalService(*DataPath));
		uint16 EnsuredPort = 0;
		CHECK(EnsureLocalServiceRunning(RunContext, EnsuredPort));
		CHECK(EnsuredPort == Port);
		CHECK(WasLocalServiceExplicitlyStopped(*DataPath));

		// A first slice that only started cannot be followed: a later stop would be indistinguishable from the uncleared marker.
		REQUIRE(StopLocalService(*DataPath));
		SetZenUpResultFilterForTesting([](FZenUpResult& Up) {
			Up.Outcome = TEXT("starting");
			Up.Port	   = 0;
		});
		ON_SCOPE_EXIT
		{
			SetZenUpResultFilterForTesting({});
		};
		FZenServiceLogCapture RetryCapture;
		CHECK(!EnsureLocalServiceRunning(RunContext, EnsuredPort));
		CHECK(RetryCapture.Count(TEXT(" up --")) == 1);
		CHECK(RetryCapture.Contains(TEXT("explicit-stop marker could not be cleared")));
	}
#endif

	SECTION("An explicit stop waits out a recovery holding the launch lock")
	{
		// Non-Windows mutexes need this directory for their lock files.
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		// Simulate recovery between marker check and launch; Stop must wait beyond one lock slice.
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "StopWaitsForLaunchLock"));

		TUniquePtr<FSystemWideCriticalSection> HeldByRecovery = MakeUnique<FSystemWideCriticalSection>(TEXT("ZenServerLaunch"), FTimespan::FromSeconds(5));
		REQUIRE(HeldByRecovery->IsValid());

		TFuture<bool> Stop = Async(EAsyncExecution::Thread, [DataPath]() { return StopLocalServiceExplicitly(*DataPath); });
		FPlatformProcess::Sleep(3.0f);
		CHECK(!Stop.IsReady());
		CHECK(!WasLocalServiceExplicitlyStopped(*DataPath));

		HeldByRecovery.Reset();
		REQUIRE(Stop.WaitFor(FTimespan::FromSeconds(30)));
		CHECK(Stop.Get());
		CHECK(WasLocalServiceExplicitlyStopped(*DataPath));
	}

	SECTION("Deleting data moves the directory aside and leaves nothing behind")
	{
		// Non-Windows mutexes need this directory for their lock files.
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "DeleteData"));
		REQUIRE(FFileHelper::SaveStringToFile(TEXT("x"), *FPaths::Combine(DataPath, TEXT("Sub"), TEXT("File.txt"))));

		CHECK(StopLocalServiceAndDeleteData(*DataPath));
		CHECK(!IFileManager::Get().DirectoryExists(*DataPath));
		TArray<FString> Leftovers;
		IFileManager::Get().FindFiles(Leftovers, *FPaths::Combine(DataPathRoot, TEXT("DeleteData.deleting-*")), /*Files*/ false, /*Directories*/ true);
		CHECK(Leftovers.IsEmpty());
	}

	SECTION("A launch waits while the launch lock is held")
	{
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		const uint16 TestPort = DefaultTestPort + 23;
		FString		 DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "LaunchWaitsForLock"));
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};
		{
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		FZenLocalServiceRunContext RunContext;
		REQUIRE(TryGetLocalServiceRunContext(RunContext));
		REQUIRE(StopLocalService(*DataPath));
		REQUIRE(WaitForLocalServiceStopped(DataPath, 5.0));

		// Simulate delete between stop and rename; a concurrent launch would lose its directory.
		TUniquePtr<FSystemWideCriticalSection> HeldByDelete = MakeUnique<FSystemWideCriticalSection>(TEXT("ZenServerLaunch"), FTimespan::FromSeconds(5));
		REQUIRE(HeldByDelete->IsValid());

		TFuture<bool> Launch = Async(EAsyncExecution::Thread, [RunContext]() {
			uint16 Port = 0;
			return EnsureLocalServiceRunning(RunContext, Port);
		});
		FPlatformProcess::Sleep(3.0f);
		CHECK(!Launch.IsReady());
		CHECK(!IsLocalServiceDataDirInUse(*DataPath));

		HeldByDelete.Reset();
		REQUIRE(Launch.WaitFor(FTimespan::FromSeconds(60)));
		CHECK(Launch.Get());
		CHECK(IsLocalServiceDataDirInUse(*DataPath));
	}

	SECTION("A launch whose caller gave up starts nothing")
	{
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		const uint16 TestPort = DefaultTestPort + 24;
		FString		 DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "LaunchAbandoned"));
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};
		{
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		FZenLocalServiceRunContext RunContext;
		REQUIRE(TryGetLocalServiceRunContext(RunContext));
		REQUIRE(StopLocalService(*DataPath));
		REQUIRE(WaitForLocalServiceStopped(DataPath, 5.0));

		// Free-lock acquisition must still honor the caller's post-acquisition cancellation.
		constexpr uint16 SeededPort = 1;
		uint16			 Port		= SeededPort;
		{
			FZenServiceLogCapture Capture;
			CHECK(!EnsureLocalServiceRunning(RunContext, Port, []() { return true; }));
			CHECK(!StartLocalService(RunContext, []() { return true; }));
			CHECK(Capture.Count(TEXT("Launching zen utility")) == 0);
		}
		CHECK(Port == SeededPort);

		// The predicate is first checked after failed acquisition; one call proves the worker reached contention.
		TUniquePtr<FSystemWideCriticalSection> HeldByOther = MakeUnique<FSystemWideCriticalSection>(TEXT("ZenServerLaunch"), FTimespan::FromSeconds(5));
		REQUIRE(HeldByOther->IsValid());
		std::atomic<int32> PredicateCalls{0};
		std::atomic<bool>  bGiveUp{false};
		TFuture<bool>	   Launch = Async(EAsyncExecution::Thread, [RunContext, &PredicateCalls, &bGiveUp]() {
			uint16 WorkerPort = SeededPort;
			return EnsureLocalServiceRunning(RunContext, WorkerPort, [&PredicateCalls, &bGiveUp]() {
				++PredicateCalls;
				return bGiveUp.load();
			}) || WorkerPort != SeededPort;
		});
		ON_SCOPE_EXIT
		{
			bGiveUp = true;
			Launch.Wait();
		};
		const double HandshakeDeadline = FPlatformTime::Seconds() + 30.0;
		while (PredicateCalls.load() < 1 && FPlatformTime::Seconds() < HandshakeDeadline)
		{
			FPlatformProcess::Sleep(0.05f);
		}
		REQUIRE(PredicateCalls.load() >= 1);
		FZenServiceLogCapture Capture;
		bGiveUp = true;
		REQUIRE(Launch.WaitFor(FTimespan::FromSeconds(10)));
		CHECK(!Launch.Get());
		CHECK(Capture.Count(TEXT("Launching zen utility")) == 0);
		HeldByOther.Reset();
		CHECK(!IsLocalServiceDataDirInUse(*DataPath));
	}

	SECTION("A migration that cannot take the install lock launches nothing, and a later initializer retries it")
	{
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		const uint16 TestPort = DefaultTestPort + 25;
		FString		 DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "MigrationLockHeld"));
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};
		if (IsZenSystemServiceInstalled())
		{
			SKIP("A zen system service is installed on this machine, and the migration would uninstall it");
		}
		Zen::Private::SetSystemServiceMigrationForTesting(true);
		ON_SCOPE_EXIT
		{
			Zen::Private::SetSystemServiceMigrationForTesting(false);
		};
		FLockHeldElsewhere HeldInstallLock(TEXT("ZenServerInstall"));
		REQUIRE(HeldInstallLock.IsHolding());

		{
			SetLifecycleLockBudgetForTesting(0.5);
			ON_SCOPE_EXIT { SetLifecycleLockBudgetForTesting({}); };
			FZenServiceLogCapture Capture;
			FScopeZenService	  ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			CHECK(!ScopeZenService.GetInstance().IsServiceRunning());
			CHECK(!ScopeZenService.GetInstance().IsServiceRunningLocally());
			CHECK(Capture.Contains(TEXT("another process holds the install lock")));
			CHECK(Capture.Count(TEXT(" up --")) == 0);
			CHECK(Capture.Count(TEXT(" down --data-dir")) == 0);
			CHECK(Capture.Count(TEXT("service status")) == 0);
		}

		HeldInstallLock.Release();
		{
			FZenServiceLogCapture Capture;
			FScopeZenService	  ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
			CHECK(Capture.Count(TEXT("service status")) == 1);
		}
	}

	SECTION("The process-wide migration stays pending after a failure and completes once")
	{
		if (IsZenSystemServiceInstalled())
		{
			SKIP("A zen system service is installed on this machine, and the migration would uninstall it");
		}
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		const uint16 TestPort = DefaultTestPort + 26;
		FString		 DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "MigrationState"));
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};
		ResetSystemServiceMigrationStateForTesting(true);
		ON_SCOPE_EXIT
		{
			ResetSystemServiceMigrationStateForTesting({});
		};

		{
			FLockHeldElsewhere HeldInstallLock(TEXT("ZenServerInstall"));
			REQUIRE(HeldInstallLock.IsHolding());
			SetLifecycleLockBudgetForTesting(0.5);
			ON_SCOPE_EXIT { SetLifecycleLockBudgetForTesting({}); };
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			CHECK(!ScopeZenService.GetInstance().IsServiceRunning());
		}
		CHECK(IsSystemServiceMigrationPendingForTesting());

		{
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(!IsSystemServiceMigrationPendingForTesting());

		REQUIRE(StopLocalService(*DataPath));
		{
			FServiceSettings Settings = MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().ExtraArgs += TEXT(" --gc-interval-seconds 4321");
			FZenServiceLogCapture Capture;
			FScopeZenService	  ScopeZenService(MoveTemp(Settings));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
			CHECK(Capture.Count(TEXT("service status")) == 0);
		}

		ResetSystemServiceMigrationStateForTesting(true);
		const FString OtherDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "MigrationStateOther"));
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*OtherDataPath))
			{
				StopLocalService(*OtherDataPath);
			}
		};
		auto MakeUnsharedSettings = [&DefaultArgs](const FString& InDataPath, uint16 InPort)
		{
			FServiceSettings Settings = MakeAutoLaunchSettings(InDataPath, DefaultArgs, InPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
			return Settings;
		};
		TFuture<bool> Other = Async(EAsyncExecution::Thread, [&MakeUnsharedSettings, &OtherDataPath, TestPort]() {
			FScopeZenService ScopeZenService(MakeUnsharedSettings(OtherDataPath, TestPort + 1));
			return ScopeZenService.GetInstance().IsServiceReady();
		});
		{
			FScopeZenService ScopeZenService(MakeUnsharedSettings(DataPath, TestPort));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		REQUIRE(Other.WaitFor(FTimespan::FromSeconds(120)));
		CHECK(Other.Get());
		CHECK(!IsSystemServiceMigrationPendingForTesting());
	}

	SECTION("A security config change that cannot stop its holder changes nothing, HostAuth included")
	{
		if (IsZenSystemServiceInstalled())
		{
			SKIP("A zen system service is installed on this machine, and the migration would uninstall it");
		}
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		const uint16  TestPort			 = DefaultTestPort + 28;
		const FString DataPath			 = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "SecurityConfig"));
		const FString SecurityConfigPath = FPaths::Combine(DataPathRoot, TEXT("security-config.json"));
		auto		  ClearStoredValues	 = []()
		{
			FPlatformMisc::DeleteStoredValue(TEXT("Epic Games"), TEXT("Zen.LowLevelTests"), TEXT("HostAuth"));
			FPlatformMisc::DeleteStoredValue(TEXT("Epic Games"), TEXT("Zen.LowLevelTests"), TEXT("GeneratedStaticKey"));
		};
		ClearStoredValues();
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
			IFileManager::Get().Delete(*SecurityConfigPath, false, false, true);
			ClearStoredValues();
		};

		auto MakeSettings = [&DataPath, &DefaultArgs, TestPort](ERemoteNetworkService RemoteNetworkService)
		{
			FServiceSettings Settings = MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().RemoteNetworkService = RemoteNetworkService;
			return Settings;
		};
		auto ReadHostAuth = []()
		{
			FString AuthJson;
			return GetLocalServiceHostAuth(AuthJson) ? AuthJson : FString();
		};
		auto ReadSecurityConfig = [&SecurityConfigPath]()
		{
			FString ConfigText;
			FFileHelper::LoadFileToString(ConfigText, *SecurityConfigPath);
			return ConfigText;
		};
		// Install-lock contention must veto migration before a security change stops the holder.
		auto CheckChangeVetoed = [&](ERemoteNetworkService RemoteNetworkService)
		{
			const FString AuthBefore   = ReadHostAuth();
			const FString ConfigBefore = ReadSecurityConfig();
			Zen::Private::SetSystemServiceMigrationForTesting(true);
			ON_SCOPE_EXIT
			{
				Zen::Private::SetSystemServiceMigrationForTesting(false);
			};
			FLockHeldElsewhere HeldInstallLock(TEXT("ZenServerInstall"));
			REQUIRE(HeldInstallLock.IsHolding());
			SetLifecycleLockBudgetForTesting(0.5);
			ON_SCOPE_EXIT { SetLifecycleLockBudgetForTesting({}); };
			FZenServiceLogCapture Capture;
			{
				FScopeZenService ScopeZenService(MakeSettings(RemoteNetworkService));
				CHECK(!ScopeZenService.GetInstance().IsServiceRunning());
			}
			CHECK(Capture.Count(TEXT(" up --")) == 0);
			CHECK(ReadHostAuth() == AuthBefore);
			CHECK(ReadSecurityConfig() == ConfigBefore);
		};

		{
			FScopeZenService ScopeZenService(MakeSettings(ERemoteNetworkService::GeneratedStaticKey));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		const FString FirstAuth = ReadHostAuth();
		REQUIRE(!FirstAuth.IsEmpty());
		REQUIRE(!ReadSecurityConfig().IsEmpty());

		CheckChangeVetoed(ERemoteNetworkService::None);
		{
			FScopeZenService ScopeZenService(MakeSettings(ERemoteNetworkService::None));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(ReadHostAuth().IsEmpty());
		CHECK(!IFileManager::Get().FileExists(*SecurityConfigPath));

		{
			FScopeZenService ScopeZenService(MakeSettings(ERemoteNetworkService::GeneratedStaticKey));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(ReadHostAuth() == FirstAuth);
		FPlatformMisc::SetStoredValue(TEXT("Epic Games"), TEXT("Zen.LowLevelTests"), TEXT("GeneratedStaticKey"), TEXT("LowLevelTestsSecondKey"));
		{
			FScopeZenService ScopeZenService(MakeSettings(ERemoteNetworkService::GeneratedStaticKey));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(ReadHostAuth().Contains(TEXT("LowLevelTestsSecondKey")));
		CHECK(ReadSecurityConfig().Contains(TEXT("LowLevelTestsSecondKey")));

		FPlatformMisc::DeleteStoredValue(TEXT("Epic Games"), TEXT("Zen.LowLevelTests"), TEXT("HostAuth"));
		{
			FScopeZenService ScopeZenService(MakeSettings(ERemoteNetworkService::GeneratedStaticKey));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(ReadHostAuth().Contains(TEXT("LowLevelTestsSecondKey")));

#if PLATFORM_WINDOWS
		// Deny file sharing to force a config-write failure.
		FPlatformMisc::SetStoredValue(TEXT("Epic Games"), TEXT("Zen.LowLevelTests"), TEXT("GeneratedStaticKey"), TEXT("LowLevelTestsThirdKey"));
		{
			HANDLE Held = ::CreateFileW(*SecurityConfigPath, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			REQUIRE(Held != INVALID_HANDLE_VALUE);
			ON_SCOPE_EXIT
			{
				::CloseHandle(Held);
			};
			const FString		  AuthBefore = ReadHostAuth();
			FZenServiceLogCapture Capture;
			{
				FScopeZenService ScopeZenService(MakeSettings(ERemoteNetworkService::GeneratedStaticKey));
				CHECK(!ScopeZenService.GetInstance().IsServiceRunning());
			}
			CHECK(Capture.Contains(TEXT("Failed to write security configuration")));
			CHECK(Capture.Count(TEXT(" up --")) == 0);
			CHECK(ReadHostAuth() == AuthBefore);
		}
#endif
	}

#if PLATFORM_WINDOWS
	SECTION("Deleting data leaves a directory that cannot be moved aside in place")
	{
		IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);

		// An open file without delete sharing prevents directory rename on Windows.
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "DeleteDataInUse"));
		FString FilePath = FPaths::Combine(DataPath, TEXT("Held.dat"));
		REQUIRE(FFileHelper::SaveStringToFile(TEXT("x"), *FilePath));
		HANDLE Held = ::CreateFileW(*FilePath, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		REQUIRE(Held != INVALID_HANDLE_VALUE);
		ON_SCOPE_EXIT
		{
			::CloseHandle(Held);
		};

		CHECK(!StopLocalServiceAndDeleteData(*DataPath));
		CHECK(IFileManager::Get().FileExists(*FilePath));
	}
#endif

	SECTION("Recovery honors an explicit stop; a hard recovery overrides only its own marker")
	{
		const uint16 TestPort  = DefaultTestPort + 18;
		FString		 DataPathA = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "RecoveryStopA"));
		FString		 DataPathB = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "RecoveryStopB"));

		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPathA))
			{
				StopLocalService(*DataPathA);
			}
		};

		FServiceSettings ZenTestServiceSettings = MakeAutoLaunchSettings(DataPathA, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);

		FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
		FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
		CHECK(ZenInstance.IsServiceReady());

		// Stop checking precedes throttling, so this assertion is independent of other sections' recovery state.
		CHECK(StopLocalServiceExplicitly(*DataPathA));
		CHECK(WaitForLocalServiceStopped(DataPathA, 5.0));
		CHECK(!ZenInstance.TryRecovery(FZenServiceInstance::ERecoveryMode::Soft));
		CHECK(!IsLocalServiceDataDirInUse(*DataPathA));

		// Hard recovery must clear only its own directory's stop marker.
		CHECK(StopLocalServiceExplicitly(*DataPathB));
		CHECK(ZenInstance.TryRecovery(FZenServiceInstance::ERecoveryMode::Hard));
		CHECK(IsLocalServiceDataDirInUse(*DataPathA));
		CHECK(!WasLocalServiceExplicitlyStopped(*DataPathA));
		CHECK(WasLocalServiceExplicitlyStopped(*DataPathB));
	}

	SECTION("Recovery evicts a server serving another directory from the shared port")
	{
		const uint16  TestPort	= DefaultTestPort + 30;
		const FString DataPathA = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("RecoveryEvictA"));
		const FString DataPathB = FPaths::ConvertRelativePathToFull(DataPathRoot / TEXT("RecoveryEvictB"));
		ON_SCOPE_EXIT
		{
			for (const FString& Path : {DataPathB, DataPathA})
			{
				if (IsLocalServiceDataDirInUse(*Path))
				{
					StopLocalService(*Path);
				}
			}
		};

		FScopeZenService ScopeA(MakeAutoLaunchSettings(DataPathA, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy));
		REQUIRE(ScopeA.GetInstance().IsServiceReady());
		REQUIRE(StopLocalService(*DataPathA));
		REQUIRE(WaitForLocalServiceStopped(DataPathA, 5.0));

		// B must hold A's port, or the assertions below exercise a plain relaunch.
		{
			FServiceSettings SettingsB = MakeAutoLaunchSettings(DataPathB, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			SettingsB.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
			FScopeZenService ScopeB(MoveTemp(SettingsB));
			REQUIRE(ScopeB.GetInstance().IsServiceReady());
		}
		uint16 PortB = 0;
		REQUIRE(TryGetLocalServicePort(*DataPathB, PortB));
		REQUIRE(PortB == TestPort);
		const uint32 PidB = GetDataDirHolderPid(DataPathB);
		REQUIRE(PidB != 0);

		FZenServiceLogCapture Capture;
		CHECK(ScopeA.GetInstance().TryRecovery(FZenServiceInstance::ERecoveryMode::Soft));
		CHECK(ScopeA.GetInstance().IsServiceReady());
		CHECK(ScopeA.GetInstance().GetEndpoint().GetPort() == TestPort);
		CHECK(IsLocalServiceDataDirInUse(*DataPathA));
		CHECK(!IsLocalServiceDataDirInUse(*DataPathB));
		CHECK(GetDataDirHolderPid(DataPathA) != PidB);
		CHECK(Capture.Contains(TEXT(" down --data-dir")));
		CHECK(!Capture.Contains(TEXT("--force")));
	}

	SECTION("Recovery leaves a replacement on another port running and does not follow it")
	{
		const uint16 TestPort		 = DefaultTestPort + 20;
		const uint16 ReplacementPort = DefaultTestPort + 21;
		FString		 DataPath		 = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "RecoveryReplacement"));

		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};

		// Disable shared-context relaunch policy to isolate recovery's decision.
		FServiceSettings StaleSettings = MakeAutoLaunchSettings(DataPath, DefaultArgs, TestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
		StaleSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
		FScopeZenService	 ScopeStale(MoveTemp(StaleSettings));
		FZenServiceInstance& StaleInstance = ScopeStale.GetInstance();
		REQUIRE(StaleInstance.IsServiceReady());

		CHECK(StopLocalService(*DataPath));
		CHECK(WaitForLocalServiceStopped(DataPath, 5.0));
		{
			FServiceSettings ReplacementSettings = MakeAutoLaunchSettings(DataPath, DefaultArgs, ReplacementPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			ReplacementSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
			FScopeZenService ScopeReplacement(MoveTemp(ReplacementSettings));
			REQUIRE(ScopeReplacement.GetInstance().IsServiceReady());
		}
		const uint32 ReplacementPid = GetDataDirHolderPid(DataPath);
		REQUIRE(ReplacementPid != 0);

		// Check PID so killing/relaunching the replacement cannot masquerade as recovery.
		CHECK(!StaleInstance.TryRecovery(FZenServiceInstance::ERecoveryMode::Soft));
		CHECK(GetDataDirHolderPid(DataPath) == ReplacementPid);
		CHECK(StaleInstance.GetEndpoint().GetPort() == TestPort);
	}

}

#if PLATFORM_WINDOWS || PLATFORM_LINUX || PLATFORM_MAC

// Require an exact tag/name argument; paths or substrings must not authorize service changes.
static bool WasTestNamedOnCommandLine(const TCHAR* Tag, const TCHAR* Name)
{
	auto ArgumentNamesThisCase = [Tag, Name](const TCHAR* Argument) -> bool {
		return FCString::Stricmp(Argument, Tag) == 0 || FCString::Stricmp(Argument, Name) == 0;
	};

#if PLATFORM_WINDOWS
	bool	NamedOnCommandLine = false;
	int32	ArgC = 0;
	LPWSTR* ArgV = ::CommandLineToArgvW(::GetCommandLineW(), &ArgC);
	if (ArgV != nullptr)
	{
		for (int32 ArgIndex = 1; (ArgIndex < ArgC) && !NamedOnCommandLine; ++ArgIndex)
		{
			NamedOnCommandLine = ArgumentNamesThisCase(ArgV[ArgIndex]);
		}
		::LocalFree(ArgV);
	}
	return NamedOnCommandLine;
#elif PLATFORM_MAC
	const int	 ArgC = *_NSGetArgc();
	char* const* ArgV = *_NSGetArgv();
	for (int ArgIndex = 1; ArgIndex < ArgC; ++ArgIndex)
	{
		if (ArgumentNamesThisCase(ANSI_TO_TCHAR(ArgV[ArgIndex])))
		{
			return true;
		}
	}
	return false;
#else
	// /proc/self/cmdline reports size zero; read its NUL-delimited contents directly.
	FILE* CommandLineFile = fopen("/proc/self/cmdline", "rb");
	if (CommandLineFile == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		fclose(CommandLineFile);
	};

	char   Buffer[4096];
	size_t Read = fread(Buffer, 1, sizeof(Buffer) - 1, CommandLineFile);
	Buffer[Read] = '\0';

	// Ignore a truncated final argument so a matching prefix cannot authorize the test.
	if (Read == sizeof(Buffer) - 1 && Buffer[Read - 1] != '\0')
	{
		while (Read > 0 && Buffer[Read - 1] != '\0')
		{
			--Read;
		}
	}

	bool   SkippedProgramName = false;
	size_t Offset = 0;
	while (Offset < Read)
	{
		const char* Argument = Buffer + Offset;
		Offset += strlen(Argument) + 1;
		if (!SkippedProgramName)
		{
			SkippedProgramName = true;
			continue;
		}
		if (ArgumentNamesThisCase(ANSI_TO_TCHAR(Argument)))
		{
			return true;
		}
	}
	return false;
#endif
}

#if PLATFORM_WINDOWS
TEST_CASE("Zen::SponsorDrainHandoff", "[.][ZenDrainRace]")
{
	using namespace UE::Zen;
	if (!WasTestNamedOnCommandLine(TEXT("[ZenDrainRace]"), TEXT("Zen::SponsorDrainHandoff")))
	{
		SKIP("Sponsor drain coverage runs only when named explicitly: FoundationTests \"[ZenDrainRace]\"");
	}
	const FString Utility = FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zen"), EBuildConfiguration::Development));
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::EngineSavedDir() / (TEXT("ZenDrainRace-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	bool bCompleted = false;
	ON_SCOPE_EXIT { if (bCompleted) { IFileManager::Get().DeleteDirectory(*Root, false, true); } };
	INFO("Test data " << TCHAR_TO_UTF8(*Root));
	for (int32 Iteration = 0; Iteration < 10; ++Iteration)
	{
		const FString DataPath = Root / FString::FromInt(Iteration);
		INFO("Iteration " << Iteration << ", handoff delay " << Iteration % 3 << "s");
		uint32 SleeperPid = 0;
		const FString Sleeper = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) / TEXT("System32/PING.EXE");
		FProcHandle Process = FPlatformProcess::CreateProc(*Sleeper, TEXT("-n 601 127.0.0.1"), true, true, true, &SleeperPid, 0, nullptr, nullptr);
		REQUIRE(Process.IsValid());
		ON_SCOPE_EXIT
		{
			FPlatformProcess::TerminateProc(Process);
			FPlatformProcess::CloseProc(Process);
			StopLocalService(*DataPath);
		};
		auto UpForOwner = [&](uint32 Owner)
		{
			FZenVerbCommand Command(TEXTVIEW("up"), EZenCrashHandler::Disabled);
			Command.Option(TEXTVIEW("--ready-timeout"), TEXT("10s"));
			Command.PathOption(TEXTVIEW("--base-dir"), FPaths::GetPath(Utility));
			Command.PassthroughPathOption(TEXTVIEW("--data-dir"), DataPath);
			Command.Passthrough(*FString::Printf(TEXT("--port %u --owner-pid %u --no-sentry --http asio --http-forceloopback"), 8650 + Iteration, Owner));
			Command.SetBudgetSeconds(25.0);
			const FZenVerbOutcome Outcome = RunZenVerbForResult(Utility, Command);
			REQUIRE(Outcome.Succeeded());
			REQUIRE(Outcome.HasResult());
			return ParseZenUpResult(Outcome.Result);
		};
		const FZenUpResult Original = UpForOwner(SleeperPid);
		REQUIRE(Original.IsUp());
		REQUIRE(Original.bSponsored);
		FPlatformProcess::TerminateProc(Process);
		const double ExitDeadline = FPlatformTime::Seconds() + 5.0;
		while (FPlatformProcess::IsProcRunning(Process) && FPlatformTime::Seconds() < ExitDeadline)
		{
			FPlatformProcess::Sleep(0.01f);
		}
		REQUIRE(!FPlatformProcess::IsProcRunning(Process));
		FPlatformProcess::Sleep(float(Iteration % 3));
		const FZenUpResult Handoff = UpForOwner(FPlatformProcess::GetCurrentProcessId());
		REQUIRE(Handoff.IsUp());
		REQUIRE(Handoff.bSponsored);
		REQUIRE(Handoff.Port != 0);
		UE_LOGF(LogZenServiceInstance, Display, "Sponsor handoff %d (delay %ds): %ls PID %u -> %ls PID %u, port %u",
			Iteration, Iteration % 3, *Original.Outcome, Original.Pid, *Handoff.Outcome, Handoff.Pid, Handoff.Port);
		FPlatformProcess::Sleep(4.0f);
		FZenHttpRequest Request(FZenServiceEndpoint(TEXTVIEW("localhost"), Handoff.Port), false, 2000, 5000);
		TArray64<uint8> Bytes;
		REQUIRE(Request.PerformBlockingDownload(TEXTVIEW("/status/status"), &Bytes, EContentType::CbObject) == FZenHttpRequest::Result::Success);
		REQUIRE(Request.GetResponseCode() == 200);
		REQUIRE(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::None);
		REQUIRE(FCbFieldView(Bytes.GetData()).IsObject());
		REQUIRE(FPaths::IsSamePath(ZenResultString(FCbFieldView(Bytes.GetData()).AsObjectView()["dataDir"]), DataPath));
	}
	bCompleted = true;
}
#endif

// Opt-in: needs a zenserver built with tests (--debug-stall-shutdown-ms is a no-op otherwise), so
// run it with UE_ZEN_BINARY_PATH naming a debug zen CLI.
TEST_CASE("Zen::DrainingShutdown", "[.][ZenDrainWait]")
{
	using namespace UE::Zen;
	if (!WasTestNamedOnCommandLine(TEXT("[ZenDrainWait]"), TEXT("Zen::DrainingShutdown")))
	{
		SKIP("Draining shutdown coverage runs only when named explicitly: FoundationTests \"[ZenDrainWait]\"");
	}
	const FString DataPathRoot = FPaths::ConvertRelativePathToFull(FPaths::EngineSavedDir() / TEXT("ZenDrainWait"));
	IFileManager::Get().DeleteDirectory(*DataPathRoot, false, true);
	Zen::Private::SetLocalInstallPathOverride(*DataPathRoot);
	SetStoredValueSectionForTesting(TEXT("Zen.LowLevelTests"));
	ON_SCOPE_EXIT
	{
		SetShutdownBudgetsForTesting({}, {});
		SetStoredValueSectionForTesting(FString());
		Zen::Private::SetLocalInstallPathOverride(TEXT(""));
	};
	auto LaunchStalling = [&DataPathRoot](const TCHAR* Name, uint16 Port, int32 StallMs)
	{
		const FString DataPath = DataPathRoot / Name;
		FServiceSettings Settings = MakeAutoLaunchSettings(DataPath, *FString::Printf(TEXT("--http asio --debug-stall-shutdown-ms %d"), StallMs), Port, FServiceAutoLaunchSettings::EInstallMode::Copy);
		Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
		FScopeZenService Scope(MoveTemp(Settings));
		REQUIRE(Scope.GetInstance().IsServiceReady());
		return DataPath;
	};
	auto StopTimed = [](const FString& DataPath, FZenServiceLogCapture& Capture)
	{
		const double Start = FPlatformTime::Seconds();
		const bool bStopped = StopLocalService(*DataPath);
		const double Elapsed = FPlatformTime::Seconds() - Start;
		CHECK(bStopped);
		CHECK(!IsLocalServiceDataDirInUse(*DataPath));
		return Elapsed;
	};

	SECTION("A draining server is waited out across slices and not forced")
	{
		SetShutdownBudgetsForTesting(3.0, {});
		const FString DataPath = LaunchStalling(TEXT("StalledShutdown"), 8680, 8000);
		ON_SCOPE_EXIT { StopLocalService(*DataPath); };
		FZenServiceLogCapture Capture;
		const double Elapsed = StopTimed(DataPath, Capture);
		if (Elapsed < 2.0)
		{
			SKIP("The server did not stall; this zenserver was built without tests");
		}
		CHECK(Elapsed >= 7.5);
		CHECK(Capture.Count(TEXT(" down --data-dir")) >= 2);
		CHECK(Capture.Contains(TEXT("--session-id ")));
		CHECK(!Capture.Contains(TEXT("--force")));
	}

	SECTION("A server still draining at the ceiling is terminated by session")
	{
		SetShutdownBudgetsForTesting(2.0, 5.0);
		const FString DataPath = LaunchStalling(TEXT("HungShutdown"), 8681, 60000);
		ON_SCOPE_EXIT { StopLocalService(*DataPath); };
		FZenServiceLogCapture Capture;
		const double Elapsed = StopTimed(DataPath, Capture);
		if (Elapsed < 2.0)
		{
			SKIP("The server did not stall; this zenserver was built without tests");
		}
		CHECK(Elapsed < 20.0);
		CHECK(Capture.Contains(TEXT("--session-id ")));
		CHECK(Capture.Contains(TEXT("--force")));
	}
}

// Opt-in: this test installs/uninstalls a real service and wipes its isolated data root.
// Windows/Linux require elevation; Mac requires a logged-in GUI session for the launchd agent.
// Hidden tags are insufficient: the harness injects [Zen]. Require explicit command-line selection.
TEST_CASE("Zen::ZenServerInterface::SystemService", "[.][ZenSystemService]")
{
	if (!WasTestNamedOnCommandLine(TEXT("[ZenSystemService]"), TEXT("Zen::ZenServerInterface::SystemService")))
	{
		SKIP("System service coverage runs only when named explicitly: FoundationTests \"[ZenSystemService]\"");
	}

	using namespace UE::Zen;
	using EInstallMode = FServiceAutoLaunchSettings::EInstallMode;
	uint16 ServiceTestPort = 8575;
	FString DefaultArgs = TEXT("--http asio");
	FString DataPathRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineSavedDir(), "ZenServerInterfaceUnitTest"));

#if PLATFORM_WINDOWS
	{
		SC_HANDLE ScmHandle = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
		if (ScmHandle == NULL)
		{
			FAIL("System service coverage requires an elevated process");
		}
		CloseServiceHandle(ScmHandle);
	}
#elif PLATFORM_LINUX
	// pkexec authentication needs a polkit agent; unattended tests cannot answer it.
	if (geteuid() != 0)
	{
		FAIL("System service coverage requires root: sudo FoundationTests \"[ZenSystemService]\"");
	}
#endif

	FString InTreeUtilityPath = FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zen"), EBuildConfiguration::Development));
	// Teardown must return errors, not throw REQUIRE from a scope-guard destructor.
	constexpr int32 UtilityLaunchFailed = MIN_int32;
	auto			RunZenServiceCommand = [&InTreeUtilityPath](const TCHAR* Args, FString& OutOutput) -> int32
	{
		int32	ReturnCode = -1;
		FString Errors;
		if (!FPlatformProcess::ExecProcess(*InTreeUtilityPath, Args, &ReturnCode, &OutOutput, &Errors))
		{
			return UtilityLaunchFailed;
		}
		// Precondition guards inspect diagnostics from either output stream.
		if (!Errors.IsEmpty())
		{
			OutOutput.Append(Errors);
		}
		return ReturnCode;
	};

	// Check service ownership before wiping files an existing service may still use.
	{
		FString StatusOutput;
		// A stopped registration can return nonzero; require explicit evidence of not-installed.
		if (RunZenServiceCommand(TEXT("service status"), StatusOutput) == UtilityLaunchFailed)
		{
			FAIL("System service coverage could not launch the in-tree zen utility at " << TCHAR_TO_UTF8(*InTreeUtilityPath));
		}
		if (!StatusOutput.Contains(TEXT("is not installed")))
		{
			FAIL("System service coverage needs the machine free of a zen system service; remove the installed one first (Windows: sc.exe delete zenserver): " << TCHAR_TO_UTF8(*StatusOutput));
		}
	}

	IFileManager::Get().DeleteDirectory(*DataPathRoot, false, true);

	Zen::Private::SetLocalInstallPathOverride(*DataPathRoot);
	Zen::Private::SetUseInstalledBinariesForTesting(true);
	ON_SCOPE_EXIT
	{
		Zen::Private::SetLocalInstallPathOverride(TEXT(""));
		Zen::Private::SetUseInstalledBinariesForTesting(false);
	};
	// Isolate HostAuth writes from the user's settings.
	SetStoredValueSectionForTesting(TEXT("Zen.LowLevelTests"));
	ON_SCOPE_EXIT
	{
		SetStoredValueSectionForTesting(FString());
	};

	// Failed sections may leave any service state; teardown retries to avoid orphaning the registration.
	auto StopAndUninstallService = [&RunZenServiceCommand](FString& OutUninstallOutput) -> int32
	{
		FString StopOutput;
		RunZenServiceCommand(TEXT("service stop"), StopOutput);

		int32		 UninstallCode = -1;
		const double UninstallStartTime = FPlatformTime::Seconds();
		do
		{
			OutUninstallOutput.Reset();
			UninstallCode = RunZenServiceCommand(TEXT("service uninstall"), OutUninstallOutput);
			// A utility launch failure cannot improve within the stop retry window.
			if ((UninstallCode == 0) || (UninstallCode == UtilityLaunchFailed))
			{
				break;
			}
			FPlatformProcess::Sleep(0.25f);
		} while (FPlatformTime::Seconds() - UninstallStartTime < 30.0);
		return UninstallCode;
	};

	ON_SCOPE_EXIT
	{
		FString CleanupOutput;
		if (StopAndUninstallService(CleanupOutput) != 0)
		{
#if PLATFORM_WINDOWS
			const TCHAR* RemovalHint = TEXT("sc.exe delete");
#elif PLATFORM_LINUX
			const TCHAR* RemovalHint = TEXT("systemctl disable --now, then remove the unit from /etc/systemd/system");
#else
			const TCHAR* RemovalHint = TEXT("launchctl bootout, then remove the plist from ~/Library/LaunchAgents");
#endif
			WARN("Test service could not be uninstalled, remove it by hand (" << TCHAR_TO_UTF8(RemovalHint) << "): " << TCHAR_TO_UTF8(*CleanupOutput));
		}
	};

	FString ServiceInstallPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "ServiceInstall"));
	FString ServiceDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "ServiceData"));

	auto MakeSystemServiceSettings = [&](const FString& ExtraArgs) -> FServiceSettings
	{
		FServiceSettings Settings;
		Settings.bSystemService = true;
		Settings.SystemServiceSettings.InstallPath = ServiceInstallPath;
		Settings.SystemServiceSettings.DataPath = ServiceDataPath;
		Settings.SystemServiceSettings.ExtraArgs = ExtraArgs;
		Settings.SystemServiceSettings.DesiredPort = ServiceTestPort;
		// Service fallback must remain inside the test's isolated data directory.
		FServiceAutoLaunchSettings& FallbackAutoLaunchSettings = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
		FallbackAutoLaunchSettings.DataPath = ServiceDataPath;
		FallbackAutoLaunchSettings.ExtraArgs = ExtraArgs;
		FallbackAutoLaunchSettings.DesiredPort = ServiceTestPort;
		FallbackAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;
		return Settings;
	};

	uint32 ServicePid = 0;
	{
		FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
		FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
		CHECK(ZenInstance.IsServiceReady());
		CHECK(IsLocalServiceDataDirInUse(*ServiceDataPath));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	{
		FZenServiceLogCapture Capture;
		FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
		CHECK(ScopeZenService.GetInstance().IsServiceReady());
		CHECK(GetDataDirHolderPid(ServiceDataPath) == ServicePid);
		CHECK(Capture.Count(TEXT("up --service --")) == 1);
		CHECK(!Capture.Contains(TEXT("Granting")));
	}

	// Registration text normalizes spacing/quotes; these changes must not trigger reinstall.
	{
		FScopeZenService ScopeZenService(MakeSystemServiceSettings(TEXT("--http  \"asio\"")));
		CHECK(ScopeZenService.GetInstance().IsServiceReady());
		CHECK(GetDataDirHolderPid(ServiceDataPath) == ServicePid);
	}

	// Restarting a current registration must not repeat an expensive recursive grant.
	{
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Capture.Contains(TEXT("Started the zen system service")));
		CHECK(!Capture.Contains(TEXT("service install")));
		CHECK(!Capture.Contains(TEXT("service start")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	// A current registration that stays stopped because the service account lost access to the data
	// directory gets the grant, then a start; it is not reinstalled and not failed.
	{
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		int32 Inspections = 0;
		int32 Grants	  = 0;
		SetDataPathAccessFilterForTesting([&Inspections](EDataPathAccess& Access) {
			if (Inspections++ == 0)
			{
				Access = EDataPathAccess::NeedsGrant;
			}
		});
		SetDataPathGrantHookForTesting([&Grants]() { ++Grants; });
		int32 Calls = 0;
		SetServiceUpResultFilterForTesting([&Calls](FZenUpResult& Up) {
			// The first start request is reported refused, as a service that cannot read its directory is.
			if (Calls++ == 0)
			{
				Up.Outcome		   = TEXT("failed");
				Up.Port			   = 0;
				Up.bServiceStarted = false;
				if (Up.Service)
				{
					Up.Service->bRunning  = false;
					Up.Service->bStarting = false;
				}
			}
		});
		ON_SCOPE_EXIT
		{
			SetDataPathAccessFilterForTesting({});
			SetDataPathGrantHookForTesting({});
			SetServiceUpResultFilterForTesting({});
		};
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Grants == 1);
		CHECK(!Capture.Contains(TEXT("service install")));
		CHECK(!Capture.Contains(TEXT("could not be started")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	for (EInstallMode InstallMode : {EInstallMode::Copy, EInstallMode::Link})
	{
		INFO("Stopped service to process and back: " << (InstallMode == EInstallMode::Copy ? "copy" : "link"));
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		uint32 ProcessModePid = 0;
		{
			FScopeZenService ScopeProcessMode(MakeAutoLaunchSettings(ServiceDataPath, DefaultArgs, ServiceTestPort, InstallMode));
			REQUIRE(ScopeProcessMode.GetInstance().IsServiceReady());
			ProcessModePid = GetDataDirHolderPid(ServiceDataPath);
			REQUIRE(ProcessModePid != 0);
		}
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Capture.Contains(TEXT("Started the zen system service")));
		CHECK(!Capture.Contains(TEXT("service install")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
		CHECK(ServicePid != ProcessModePid);
	}

	// Service replay must use the service manager, not spawn its executable as a process.
	{
		FZenLocalServiceRunContext RunContext;
		REQUIRE(TryGetLocalServiceRunContext(RunContext));
		CHECK(RunContext.IsSystemService());

		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		REQUIRE(StopLocalServiceExplicitly(*ServiceDataPath));
		CHECK(!StartLocalService(RunContext, []() { return true; }));
		CHECK(WasLocalServiceExplicitlyStopped(*ServiceDataPath));
		CHECK(StartLocalService(RunContext));
		CHECK(!WasLocalServiceExplicitlyStopped(*ServiceDataPath));
		FString UpOutput;
		CHECK(RunZenServiceCommand(TEXT("up --service"), UpOutput) == 0);

		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		REQUIRE(StopLocalServiceExplicitly(*ServiceDataPath));
		uint16 EnsuredPort = 0;
		CHECK(EnsureLocalServiceRunning(RunContext, EnsuredPort));
		CHECK(!WasLocalServiceExplicitlyStopped(*ServiceDataPath));
		CHECK(EnsuredPort == ServiceTestPort);
		CHECK(RunZenServiceCommand(TEXT("up --service"), UpOutput) == 0);

		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	// Elevated tests cannot prove prompt behavior; inspect the absence of --allow-elevation.
	const FString ChangedArgs = WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds 54321")).ToString();
	{
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Capture.Contains(TEXT("up --service --ready-timeout")));
		CHECK(!Capture.Contains(TEXT("up --service --allow-elevation")));
		CHECK(Capture.Contains(TEXT("service install")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	// An install whose launcher was abandoned may still be changing the registration; nothing may run beside it.
	auto AbandonServiceInstall = [](const FString& CommandLine, int& ReturnCode, bool& bAbandoned) -> TOptional<bool>
	{
		if (!CommandLine.Contains(TEXT("service install")))
		{
			return {};
		}
		bAbandoned = true;
		return false;
	};
	{
		SetElevatedUtilityFilterForTesting(AbandonServiceInstall);
		ON_SCOPE_EXIT
		{
			SetElevatedUtilityFilterForTesting({});
		};
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
			CHECK(!ScopeZenService.GetInstance().IsServiceRunningLocally());
			CHECK(!ScopeZenService.GetInstance().GetEndpoint().IsResolved());
		}
		CHECK(Capture.Contains(TEXT("may still be in progress")));
		CHECK(!Capture.Contains(TEXT("up --ready-timeout")));
		CHECK(!Capture.Contains(TEXT("service uninstall")));
		CHECK(GetDataDirHolderPid(ServiceDataPath) == ServicePid);
	}

	// A security change whose restart did not happen must still be owed to the next initializer,
	// even though the configuration file it finds is already current.
	{
		FServiceSettings SecuredSettings = MakeSystemServiceSettings(ChangedArgs);
		SecuredSettings.SystemServiceSettings.RemoteNetworkService = ERemoteNetworkService::GeneratedStaticKey;
		const FString SecurityConfigPath = FPaths::Combine(ServiceInstallPath, TEXT("security-config.json"));
		{
			FScopeZenService ScopeZenService{FServiceSettings(SecuredSettings)};
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		REQUIRE(IFileManager::Get().FileExists(*SecurityConfigPath));
		const uint32 SecuredPid = GetDataDirHolderPid(ServiceDataPath);
		REQUIRE(SecuredPid != 0);

		REQUIRE(FFileHelper::SaveStringToFile(TEXT("{}"), *SecurityConfigPath));

		// The restart owed must be recorded before anything changes; when it cannot be, nothing changes.
		{
			const FString MarkerPath = SecurityConfigPath + TEXT(".restart-pending");
			REQUIRE(IFileManager::Get().MakeDirectory(*MarkerPath));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*MarkerPath, false, true);
			};
			FString AuthBefore;
			GetLocalServiceHostAuth(AuthBefore);
			FZenServiceLogCapture Capture;
			{
				FScopeZenService ScopeZenService{FServiceSettings(SecuredSettings)};
				CHECK(!ScopeZenService.GetInstance().IsServiceRunningLocally());
				CHECK(!ScopeZenService.GetInstance().GetEndpoint().IsResolved());
			}
			CHECK(Capture.Contains(TEXT("could not be written to record the restart")));
			CHECK(!Capture.Contains(TEXT("Writing security configuration")));
			CHECK(!Capture.Contains(TEXT("service install")));
			CHECK(!Capture.Contains(TEXT("up --ready-timeout")));
			FString StaleConfig;
			REQUIRE(FFileHelper::LoadFileToString(StaleConfig, *SecurityConfigPath));
			CHECK(StaleConfig == TEXT("{}"));
			FString AuthAfter;
			GetLocalServiceHostAuth(AuthAfter);
			CHECK(AuthAfter == AuthBefore);
			CHECK(GetDataDirHolderPid(ServiceDataPath) == SecuredPid);
		}
		{
			SetElevatedUtilityFilterForTesting(AbandonServiceInstall);
			ON_SCOPE_EXIT
			{
				SetElevatedUtilityFilterForTesting({});
			};
			FZenServiceLogCapture Capture;
			{
				FScopeZenService ScopeZenService{FServiceSettings(SecuredSettings)};
				CHECK(!ScopeZenService.GetInstance().IsServiceRunningLocally());
			}
			CHECK(Capture.Contains(TEXT("Writing security configuration")));
			CHECK(Capture.Contains(TEXT("may still be in progress")));
			CHECK(GetDataDirHolderPid(ServiceDataPath) == SecuredPid);
		}
		{
			FZenServiceLogCapture Capture;
			{
				FScopeZenService ScopeZenService{FServiceSettings(SecuredSettings)};
				CHECK(ScopeZenService.GetInstance().IsServiceReady());
			}
			CHECK(!Capture.Contains(TEXT("Writing security configuration")));
			CHECK(Capture.Contains(TEXT("service install")));
			CHECK(GetDataDirHolderPid(ServiceDataPath) != SecuredPid);
		}
		{
			FZenServiceLogCapture Capture;
			{
				FScopeZenService ScopeZenService{FServiceSettings(SecuredSettings)};
				CHECK(ScopeZenService.GetInstance().IsServiceReady());
			}
			CHECK(!Capture.Contains(TEXT("service install")));
		}

		// Back to the unsecured registration the following blocks expect.
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(!IFileManager::Get().FileExists(*SecurityConfigPath));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	auto EditRecordedRunContext = [&DataPathRoot](TFunctionRef<void(FJsonObject&)> Edit)
	{
		const FString RunContextPath = FPaths::Combine(DataPathRoot, TEXT("zenserver.runcontext"));
		FString		  RunContextText;
		REQUIRE(FFileHelper::LoadFileToString(RunContextText, *RunContextPath));
		TSharedPtr<FJsonObject> RunContextObject;
		REQUIRE(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RunContextText), RunContextObject));
		Edit(*RunContextObject);
		RunContextText.Reset();
		REQUIRE(FJsonSerializer::Serialize(RunContextObject.ToSharedRef(), TJsonWriterFactory<>::Create(&RunContextText)));
		REQUIRE(FFileHelper::SaveStringToFile(RunContextText, *RunContextPath));
	};

	{
		EditRecordedRunContext([](FJsonObject& Context) { Context.SetStringField(TEXT("CommandlineArguments"), TEXT("--stale")); });

		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Capture.Contains(TEXT("up --service --ready-timeout")));
		CHECK(Capture.Contains(TEXT("Started the zen system service")));
		CHECK(!Capture.Contains(TEXT("service install")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	// Inject queued-start state unavailable on this platform; this is not systemd integration coverage.
	auto ReportQueuedStart = [](FZenUpResult& Up)
	{
		Up.Outcome = TEXT("starting");
		Up.Port	   = 0;
		if (Up.Service)
		{
			Up.Service->bRunning  = false;
			Up.Service->bStarting = false;
		}
	};
	auto CheckLeftStarting = [](FZenServiceInstance& ZenInstance, FZenServiceLogCapture& Capture)
	{
		CHECK(!ZenInstance.IsServiceRunning());
		// No resolved endpoint: nothing may be sent to whatever listens on the default port.
		CHECK(!ZenInstance.GetEndpoint().IsResolved());
		CHECK(Capture.Contains(TEXT("it is left starting")));
		CHECK(!Capture.Contains(TEXT("could not be started")));
		CHECK(!Capture.Contains(TEXT("Unknown error starting")));
		CHECK(!Capture.Contains(TEXT("up --ready-timeout")));
	};

	{
		SetServiceUpResultFilterForTesting(ReportQueuedStart);
		ON_SCOPE_EXIT
		{
			SetServiceUpResultFilterForTesting({});
		};
		FZenServiceLogCapture Capture;
		FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
		CheckLeftStarting(ScopeZenService.GetInstance(), Capture);
		CHECK(Capture.Count(TEXT("up --service --")) == 1);
		CHECK(!Capture.Contains(TEXT("service install")));
	}

	// Connect settings default to running, which a service left starting must not inherit.
	{
		SetServiceUpResultFilterForTesting(ReportQueuedStart);
		ON_SCOPE_EXIT
		{
			SetServiceUpResultFilterForTesting({});
		};
		FServiceSettings Settings = MakeSystemServiceSettings(ChangedArgs);
		Settings.SettingsVariant.Emplace<FServiceConnectSettings>();
		FZenServiceLogCapture Capture;
		FScopeZenService	  ScopeZenService(MoveTemp(Settings));
		CheckLeftStarting(ScopeZenService.GetInstance(), Capture);
	}

	// A recorded process-mode context stops the holder first; stop the service through its manager so
	// that stop finds a free directory instead of waiting out a service-hosted shutdown.
	auto StopServiceForProcessModeContext = [&RunZenServiceCommand]()
	{
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
	};

	// Unknown/mismatched registration cannot justify recording a starting context.
	auto CheckLeftStartingRecordsNothing = [&](TFunction<void(FZenUpResult&)> Filter)
	{
		StopServiceForProcessModeContext();
		EditRecordedRunContext([](FJsonObject& Context) {
			Context.SetStringField(TEXT("Executable"), TEXT("process-mode/zenserver"));
			Context.SetBoolField(TEXT("SystemService"), false);
		});
		SetServiceUpResultFilterForTesting(MoveTemp(Filter));
		ON_SCOPE_EXIT
		{
			SetServiceUpResultFilterForTesting({});
		};
		{
			FZenServiceLogCapture Capture;
			FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
			CheckLeftStarting(ScopeZenService.GetInstance(), Capture);
		}
		FZenLocalServiceRunContext RecordedContext;
		REQUIRE(TryGetLocalServiceRunContext(RecordedContext));
		CHECK(!RecordedContext.IsSystemService());
	};
	CheckLeftStartingRecordsNothing([ReportQueuedStart](FZenUpResult& Up) {
		ReportQueuedStart(Up);
		if (Up.Service)
		{
			Up.Service->Executable = TEXT("elsewhere/zenserver");
		}
	});
	CheckLeftStartingRecordsNothing([ReportQueuedStart](FZenUpResult& Up) {
		ReportQueuedStart(Up);
		Up.Service.Reset();
	});

	// A starting service context prevents a later initializer mistaking it for a process holder.
	{
		StopServiceForProcessModeContext();
		EditRecordedRunContext([](FJsonObject& Context) {
			Context.SetStringField(TEXT("Executable"), TEXT("process-mode/zenserver"));
			Context.SetBoolField(TEXT("SystemService"), false);
		});
		{
			SetServiceUpResultFilterForTesting(ReportQueuedStart);
			ON_SCOPE_EXIT
			{
				SetServiceUpResultFilterForTesting({});
			};
			FZenServiceLogCapture Capture;
			FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
			CheckLeftStarting(ScopeZenService.GetInstance(), Capture);
			CHECK(Capture.Contains(TEXT(" down --data-dir")));
		}
		FZenLocalServiceRunContext RecordedContext;
		REQUIRE(TryGetLocalServiceRunContext(RecordedContext));
		CHECK(RecordedContext.IsSystemService());

		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(!Capture.Contains(TEXT(" down --data-dir")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

#if PLATFORM_WINDOWS
	// Force missing access on each attempt to exercise the two-grant bound.
	const FString GrantArgs = WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds 999")).ToString();
	{
		int32 Grants = 0;
		SetDataPathAccessFilterForTesting([](EDataPathAccess& Access) { Access = EDataPathAccess::NeedsGrant; });
		SetDataPathGrantHookForTesting([&Grants]() { ++Grants; });
		ON_SCOPE_EXIT
		{
			SetDataPathAccessFilterForTesting({});
			SetDataPathGrantHookForTesting({});
		};
		FZenServiceLogCapture Capture;
		FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(GrantArgs));
		CHECK(!ScopeZenService.GetInstance().IsServiceRunning());
		CHECK(Grants == 2);
		CHECK(Capture.Count(TEXT("up --service --")) == 3);
		CHECK(Capture.Contains(TEXT("keeps being removed")));
		CHECK(!Capture.Contains(TEXT("service install")));
	}

	// Grants hold only preparation; unrelated launches/install-lock acquisition must remain possible.
	{
		std::atomic<bool> bInGrant{false};
		std::atomic<bool> bReleaseGrant{false};
		int32			  Inspections = 0;
		SetDataPathAccessFilterForTesting([&Inspections](EDataPathAccess& Access) {
			Access = (Inspections++ == 0) ? EDataPathAccess::NeedsGrant : EDataPathAccess::Error;
		});
		SetDataPathGrantHookForTesting([&bInGrant, &bReleaseGrant]() {
			bInGrant = true;
			while (!bReleaseGrant)
			{
				FPlatformProcess::Sleep(0.05f);
			}
		});
		TFuture<bool> Initializer = Async(EAsyncExecution::Thread, [&MakeSystemServiceSettings, &GrantArgs]() {
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(GrantArgs));
			return ScopeZenService.GetInstance().IsServiceRunning();
		});
		ON_SCOPE_EXIT
		{
			bReleaseGrant = true;
			Initializer.Wait();
			SetDataPathAccessFilterForTesting({});
			SetDataPathGrantHookForTesting({});
		};
		const double GrantDeadline = FPlatformTime::Seconds() + 120.0;
		while (!bInGrant && FPlatformTime::Seconds() < GrantDeadline)
		{
			FPlatformProcess::Sleep(0.05f);
		}
		REQUIRE(bInGrant);

		{
			FSystemWideCriticalSection InstallCriticalSection(TEXT("ZenServerInstall"), FTimespan::FromSeconds(1));
			CHECK(InstallCriticalSection.IsValid());
		}
		{
			FSystemWideCriticalSection PreparationCriticalSection(TEXT("ZenServerServicePreparation"), FTimespan::FromSeconds(1));
			CHECK(!PreparationCriticalSection.IsValid());
		}
		const FString UnrelatedDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "UnrelatedDuringGrant"));
		{
			FServiceSettings Unrelated = MakeAutoLaunchSettings(UnrelatedDataPath, DefaultArgs, ServiceTestPort + 1, FServiceAutoLaunchSettings::EInstallMode::Copy);
			Unrelated.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
			FScopeZenService ScopeZenService(MoveTemp(Unrelated));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		StopLocalService(*UnrelatedDataPath);
		{
			SetLifecycleLockBudgetForTesting(0.5);
			ON_SCOPE_EXIT { SetLifecycleLockBudgetForTesting({}); };
			FZenServiceLogCapture Capture;
			FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(GrantArgs));
			CHECK(!ScopeZenService.GetInstance().IsServiceRunning());
			CHECK(Capture.Contains(TEXT("Could not acquire ZenServerServicePreparation")));
		}

		FZenServiceLogCapture Capture;
		bReleaseGrant = true;
		REQUIRE(Initializer.WaitFor(FTimespan::FromSeconds(120)));
		CHECK(!Initializer.Get());
		CHECK(Inspections == 2);
		CHECK(Capture.Contains(TEXT("could not be inspected")));
		CHECK(!Capture.Contains(TEXT("service install")));
	}
#endif

	{
		EditRecordedRunContext([](FJsonObject& Context) { Context.SetStringField(TEXT("CommandlineArguments"), TEXT("--stale")); });
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		int32 Calls = 0;
		SetServiceUpResultFilterForTesting([&Calls, ReportQueuedStart](FZenUpResult& Up) {
			if (++Calls > 1)
			{
				ReportQueuedStart(Up);
				return;
			}
			Up.Outcome = TEXT("failed");
			Up.Port	   = 0;
			if (Up.Service)
			{
				Up.Service->bRunning  = false;
				Up.Service->bStarting = false;
			}
		});
		ON_SCOPE_EXIT
		{
			SetServiceUpResultFilterForTesting({});
		};
		FZenServiceLogCapture Capture;
		FScopeZenService	  ScopeZenService(MakeSystemServiceSettings(ChangedArgs));
		CheckLeftStarting(ScopeZenService.GetInstance(), Capture);
		CHECK(Calls == 2);
		CHECK(Capture.Contains(TEXT("up --service --allow-elevation")));
		CHECK(!Capture.Contains(TEXT("service install")));
	}

	// Queued startup after reinstall is not an installation failure.
	{
		int32 Calls = 0;
		SetServiceUpResultFilterForTesting([&Calls, ReportQueuedStart](FZenUpResult& Up) {
			if (++Calls > 1)
			{
				ReportQueuedStart(Up);
				return;
			}
			Up.Outcome = TEXT("starting");
			Up.Port	   = 0;
		});
		ON_SCOPE_EXIT
		{
			SetServiceUpResultFilterForTesting({});
		};
		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(*WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds 777"))));
			CheckLeftStarting(ScopeZenService.GetInstance(), Capture);
		}
		CHECK(Calls == 2);
		CHECK(Capture.Contains(TEXT("service install")));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	{
		FScopeZenService ScopeZenService(MakeSystemServiceSettings(*WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds 12345"))));
		CHECK(ScopeZenService.GetInstance().IsServiceReady());
		uint32 ReinstalledPid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ReinstalledPid != 0);
		CHECK(ReinstalledPid != ServicePid);
	}

	// A server serving another directory on the service port is stopped before installation; the
	// registration cannot bind its port otherwise.
	{
		const FString ForeignDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "ForeignOnServicePort"));
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceDataDirInUse(*ForeignDataPath))
			{
				StopLocalService(*ForeignDataPath);
			}
		};
		FString StopOutput;
		REQUIRE(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		{
			FServiceSettings Foreign = MakeAutoLaunchSettings(ForeignDataPath, DefaultArgs, ServiceTestPort, FServiceAutoLaunchSettings::EInstallMode::Copy);
			Foreign.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext = false;
			FScopeZenService ScopeForeign(MoveTemp(Foreign));
			REQUIRE(ScopeForeign.GetInstance().IsServiceReady());
		}
		uint16 ForeignPort = 0;
		REQUIRE(TryGetLocalServicePort(*ForeignDataPath, ForeignPort));
		REQUIRE(ForeignPort == ServiceTestPort);

		FZenServiceLogCapture Capture;
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(*WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds 2468"))));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
		}
		CHECK(Capture.Contains(TEXT("service install")));
		CHECK(Capture.Contains(TEXT(" down --data-dir")));
		CHECK(Capture.Contains(TEXT("--session-id ")));
		CHECK(!Capture.Contains(TEXT("--force")));
		CHECK(!IsLocalServiceDataDirInUse(*ForeignDataPath));
		ServicePid = GetDataDirHolderPid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	// Single-shot stop/uninstall verifies that stop waits for SCM completion.
	{
		FString StopOutput;
		CHECK(RunZenServiceCommand(TEXT("service stop"), StopOutput) == 0);
		FString UninstallOutput;
		CHECK(RunZenServiceCommand(TEXT("service uninstall"), UninstallOutput) == 0);

		// Bare service status retains compatibility with console-text consumers.
		FString StatusOutput;
		int32 StatusCode = RunZenServiceCommand(TEXT("service status"), StatusOutput);
		CHECK(StatusCode != 0);
		CHECK(StatusOutput.Contains(TEXT("is not installed")));

		// Structured status represents not-installed as a successful query.
		FString ResultPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, TEXT("service-status.cbo")));
		FString ResultStatusOutput;
		int32 ResultStatusCode =
			RunZenServiceCommand(*WriteToString<256>(TEXT("service status --output-path \""), ResultPath, TEXT("\"")), ResultStatusOutput);
		CHECK(ResultStatusCode == 0);
		CHECK(IFileManager::Get().FileSize(*ResultPath) > 0);
	}

	// Programs skip editor migration; the hook enables that path without changing the executable.
	const FString RunContextPath	  = FPaths::Combine(DataPathRoot, TEXT("zenserver.runcontext"));
	const FString SavedRunContextPath = FPaths::Combine(DataPathRoot, TEXT("zenserver.runcontext.saved"));

	auto StopServingDataPath = [&ServiceDataPath]()
	{
		StopLocalService(*ServiceDataPath);
		const double StartTime = FPlatformTime::Seconds();
		while (IsLocalServiceDataDirInUse(*ServiceDataPath) && (FPlatformTime::Seconds() - StartTime < 10.0))
		{
			FPlatformProcess::Sleep(0.5f);
		}
	};

	auto InstallService = [&]() -> uint32
	{
		{
			FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		const uint32 Pid = GetDataDirHolderPid(ServiceDataPath);
		REQUIRE(Pid != 0);
		return Pid;
	};

	// Restore process context to reach up with the service holder intact, bypassing stop-first.
	auto RecordProcessModeRunContext = [&](EInstallMode InstallMode)
	{
		{
			FScopeZenService ScopeZenService(MakeAutoLaunchSettings(ServiceDataPath, DefaultArgs, ServiceTestPort, InstallMode));
			REQUIRE(ScopeZenService.GetInstance().IsServiceReady());
		}
		REQUIRE(IFileManager::Get().Copy(*SavedRunContextPath, *RunContextPath) == COPY_OK);
		StopServingDataPath();
	};

	auto RestoreProcessModeRunContext = [&]()
	{
		REQUIRE(IFileManager::Get().Copy(*RunContextPath, *SavedRunContextPath) == COPY_OK);
	};

	auto CheckMigratedInitialize = [&](uint32 InstalledServicePid, EInstallMode InstallMode)
	{
		Zen::Private::SetSystemServiceMigrationForTesting(true);
		ON_SCOPE_EXIT
		{
			Zen::Private::SetSystemServiceMigrationForTesting(false);
		};
		{
			FScopeZenService	 ScopeZenService(MakeAutoLaunchSettings(ServiceDataPath, DefaultArgs, ServiceTestPort, InstallMode));
			FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
			CHECK(ZenInstance.IsServiceReady());

			const uint32 HolderPid = GetDataDirHolderPid(ServiceDataPath);
			CHECK(HolderPid != 0);
			CHECK(HolderPid != InstalledServicePid);

			uint16 ServedPort = 0;
			CHECK(TryGetLocalServicePort(*ServiceDataPath, ServedPort));
			CHECK(ZenInstance.GetEndpoint().GetPort() == ServedPort);

			FString StatusOutput;
			RunZenServiceCommand(TEXT("service status"), StatusOutput);
			CHECK(StatusOutput.Contains(TEXT("is not installed")));
		}
		StopServingDataPath();
	};

	for (EInstallMode InstallMode : {EInstallMode::Copy, EInstallMode::Link})
	{
		INFO("Service migration target: " << (InstallMode == EInstallMode::Copy ? "copy" : "link"));
		{
			const uint32 InstalledServicePid = InstallService();
			CheckMigratedInitialize(InstalledServicePid, InstallMode);
		}

		{
			RecordProcessModeRunContext(InstallMode);
			const uint32 InstalledServicePid = InstallService();
			RestoreProcessModeRunContext();
			CheckMigratedInitialize(InstalledServicePid, InstallMode);
		}

		// A reconstructed up result lacks service identity; migration must still invalidate it.
		{
			RecordProcessModeRunContext(InstallMode);
			const uint32 InstalledServicePid = InstallService();
			RestoreProcessModeRunContext();
			Zen::Private::DiscardNextZenUpResultForTesting();
			CheckMigratedInitialize(InstalledServicePid, InstallMode);
		}

		// Security updates stop holders before AutoLaunch, so migration must precede that stop.
		{
			RecordProcessModeRunContext(InstallMode);
			const uint32 InstalledServicePid = InstallService();
			RestoreProcessModeRunContext();
			REQUIRE(FFileHelper::SaveStringToFile(TEXT("{}"), *FPaths::Combine(DataPathRoot, TEXT("security-config.json"))));
			CheckMigratedInitialize(InstalledServicePid, InstallMode);
		}
	}

	enum class ETestMode
	{
		Service,
		Link,
		Copy
	};
	const ETestMode Modes[] = {ETestMode::Service, ETestMode::Link, ETestMode::Copy,
		ETestMode::Service, ETestMode::Copy, ETestMode::Link, ETestMode::Service};
	uint32 PreviousPid = 0;
	ON_SCOPE_EXIT
	{
		Zen::Private::SetSystemServiceMigrationForTesting(false);
		StopServingDataPath();
	};
	for (int32 Step = 0; Step < UE_ARRAY_COUNT(Modes); ++Step)
	{
		const ETestMode Mode = Modes[Step];
		INFO("Live install-mode transition step " << Step << ": " << (Mode == ETestMode::Service ? "service" : Mode == ETestMode::Link ? "link" : "copy"));
		const bool bService = Mode == ETestMode::Service;
		Zen::Private::SetSystemServiceMigrationForTesting(!bService);
		FServiceSettings Settings = bService ? MakeSystemServiceSettings(DefaultArgs)
			: MakeAutoLaunchSettings(ServiceDataPath, DefaultArgs, ServiceTestPort,
				Mode == ETestMode::Link ? EInstallMode::Link : EInstallMode::Copy);
		FZenServiceLogCapture Capture;
		FScopeZenService Scope{FServiceSettings(Settings)};
		REQUIRE(Scope.GetInstance().IsServiceReady());
		const uint32 Pid = GetDataDirHolderPid(ServiceDataPath);
		REQUIRE(Pid != 0);
		CHECK(Pid != PreviousPid);
		if (PreviousPid != 0)
		{
			CHECK(!FPlatformProcess::IsApplicationRunning(PreviousPid));
		}
		uint16 Port = 0;
		REQUIRE(TryGetLocalServicePort(*ServiceDataPath, Port));
		CHECK(Scope.GetInstance().GetEndpoint().GetPort() == Port);
		FZenLocalServiceRunContext Context;
		REQUIRE(TryGetLocalServiceRunContext(Context));
		CHECK(Context.IsSystemService() == bService);
		CHECK(FPaths::IsSamePath(Context.GetDataPath(), ServiceDataPath));
		if (bService || Mode == ETestMode::Copy)
		{
			CHECK(FPaths::IsSamePath(FPaths::GetPath(Context.GetExecutable()), bService ? ServiceInstallPath : DataPathRoot));
		}
		else
		{
			CHECK(IFileManager::Get().FileExists(*FPaths::Combine(DataPathRoot, TEXT("zen.link"))));
			CHECK(!FPaths::IsSamePath(FPaths::GetPath(Context.GetExecutable()), DataPathRoot));
			CHECK(!FPaths::IsSamePath(FPaths::GetPath(Context.GetExecutable()), ServiceInstallPath));
		}
		FString StatusOutput;
		RunZenServiceCommand(TEXT("service status"), StatusOutput);
		CHECK(StatusOutput.Contains(TEXT("is not installed")) == !bService);
		CHECK(!Capture.Contains(TEXT("--force")));
		// Identical settings must reuse the switched-to holder, not merely reach another ready process.
		FScopeZenService Reused{FServiceSettings(Settings)};
		CHECK(Reused.GetInstance().IsServiceReady());
		CHECK(GetDataDirHolderPid(ServiceDataPath) == Pid);
		PreviousPid = Pid;
	}

}

#endif

}
#endif

#endif
