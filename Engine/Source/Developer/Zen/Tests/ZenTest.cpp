// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS


#include "TestHarness.h"

#if WITH_EDITORONLY_DATA
#include "Experimental/ZenServerInterface.h"
#include "Containers/ArrayView.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/CompactBinaryWriter.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include "../Private/ZenServerState.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include <winsvc.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if PLATFORM_UNIX || PLATFORM_MAC
#include <atomic>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#if PLATFORM_MAC
#include <crt_externs.h>
#endif

namespace UE
{

#if PLATFORM_UNIX || PLATFORM_MAC
// Written from a signal handler, so it has to be a plain object with static storage.
static std::atomic<int32> GZenTestAlarmCount{0};
#endif

TEST_CASE("Zen::ZenServerInterface", "[Zen][Basic]")
{
	using namespace UE::Zen;
	uint16 DefaultTestPort = 8559;
	FString DefaultArgs = TEXT("--http asio");
	FString DataPathRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineSavedDir(), "ZenServerInterfaceUnitTest"));
	FString DefaultDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "Default"));
	IFileManager::Get().DeleteDirectory(*DataPathRoot, false, true);

	auto ReadLockFilePid = [](const FString& InDataPath) -> uint32
	{
		ZenLockFileData LockState = ZenLockFileData::ReadCbLockFile(*FPaths::Combine(InDataPath, TEXT(".lock")));
		return LockState.IsValid ? LockState.ProcessId : 0;
	};

	auto SpawnSleeperProcess = [](uint32& OutPid) -> FProcHandle
	{
#if PLATFORM_WINDOWS
		// The system volume is not necessarily C:, and an unresolvable path fails a REQUIRE and takes
		// every sibling section with it.
		FString SystemRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot"));
		if (SystemRoot.IsEmpty())
		{
			SystemRoot = TEXT("C:\\Windows");
		}
		// Long enough that a sleeper never exits on its own inside a section: the sponsor test spends a
		// zenserver launch, a 4s settle and a wait of up to 20s before it kills them deliberately, and a
		// sleeper dying by itself would shut the server down for a reason the test would misread.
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
			if (!IsLocalServiceRunning(*InDataPath))
			{
				return true;
			}
			FPlatformProcess::Sleep(0.25f);
		}
		return !IsLocalServiceRunning(*InDataPath);
	};

	Zen::Private::SetLocalInstallPathOverride(*DataPathRoot);
	ON_SCOPE_EXIT
	{
		Zen::Private::SetLocalInstallPathOverride(TEXT(""));
	};

	SECTION("Basic AutoLaunch and Shutdown (copy)")
	{
		for (int Iteration = 0; Iteration < 4; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);
				CHECK(ReadLockFilePid(DefaultDataPath) != 0);
				CHECK(StopLocalService(*DefaultDataPath));
				CHECK(!IsLocalServiceRunning(*DefaultDataPath));
			}
		}
	}

	SECTION("Basic AutoLaunch and Shutdown (link)")
	{
		for (int Iteration = 0; Iteration < 4; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Link;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);
				CHECK(ReadLockFilePid(DefaultDataPath) != 0);
				CHECK(StopLocalService(*DefaultDataPath));
				CHECK(!IsLocalServiceRunning(*DefaultDataPath));
			}
		}
	}

	SECTION("Overlapping AutoLaunch and Shutdown (copy)")
	{
		uint32 InitialPid = 0;
		for (int Iteration = 0; Iteration < 11; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = ReadLockFilePid(DefaultDataPath);
				CHECK(LockPid != 0);
				if (Iteration == 0)
				{
					InitialPid = LockPid;
				}
				else
				{
					// Matching settings must reuse the running instance, not relaunch it
					CHECK(LockPid == InitialPid);
				}
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(!IsLocalServiceRunning(*DefaultDataPath));
	}

	SECTION("Overlapping AutoLaunch and Shutdown (link)")
	{
		uint32 InitialPid = 0;
		for (int Iteration = 0; Iteration < 11; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Link;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = ReadLockFilePid(DefaultDataPath);
				CHECK(LockPid != 0);
				if (Iteration == 0)
				{
					InitialPid = LockPid;
				}
				else
				{
					// Matching settings must reuse the running instance, not relaunch it
					CHECK(LockPid == InitialPid);
				}
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(!IsLocalServiceRunning(*DefaultDataPath));
	}

	SECTION("Overlapping AutoLaunch and Shutdown With DataPath Shared And Differing Args (copy)")
	{
		uint32 PreviousPid = 0;
		for (int Iteration = 0; Iteration < 11; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = *WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds "), (Iteration+1)*1000);
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = ReadLockFilePid(DefaultDataPath);
				CHECK(LockPid != 0);
				// Differing args must shut down the running instance and relaunch
				CHECK(LockPid != PreviousPid);
				PreviousPid = LockPid;
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(!IsLocalServiceRunning(*DefaultDataPath));
	}

	SECTION("Overlapping AutoLaunch and Shutdown With DataPath Shared And Differing Args (link)")
	{
		uint32 PreviousPid = 0;
		for (int Iteration = 0; Iteration < 11; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = *WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds "), (Iteration + 1) * 1000);
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Link;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = ReadLockFilePid(DefaultDataPath);
				CHECK(LockPid != 0);
				// Differing args must shut down the running instance and relaunch
				CHECK(LockPid != PreviousPid);
				PreviousPid = LockPid;
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(!IsLocalServiceRunning(*DefaultDataPath));
	}

	SECTION("Overlapping AutoLaunch and Shutdown With DataPath Shared And Differing Args (alternating)")
	{
		uint32 PreviousPid = 0;
		for (int Iteration = 0; Iteration < 11; ++Iteration)
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DefaultDataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = *WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds "), (Iteration + 1) * 1000);
			ZenTestAutoLaunchSettings.DesiredPort = DefaultTestPort;
			ZenTestAutoLaunchSettings.InstallMode = ((Iteration & 1) == 0) ? FServiceAutoLaunchSettings::EInstallMode::Copy : FServiceAutoLaunchSettings::EInstallMode::Link;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());

				CHECK(IsLocalServiceRunning(*DefaultDataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);

				uint32 LockPid = ReadLockFilePid(DefaultDataPath);
				CHECK(LockPid != 0);
				// Differing args must shut down the running instance and relaunch
				CHECK(LockPid != PreviousPid);
				PreviousPid = LockPid;
			}
		}
		CHECK(StopLocalService(*DefaultDataPath));
		CHECK(!IsLocalServiceRunning(*DefaultDataPath));
	}

	SECTION("Port occupied by a different data path is shut down")
	{
		const uint16 TestPort = DefaultTestPort + 11;
		FString DataPathA = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "PortConflictA"));
		FString DataPathB = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "PortConflictB"));

		// The A instance is left running for the code under test to shut down, so it has no owning scope.
		// If that shutdown regresses it holds the port and DataPathA for the rest of the process, and the
		// DeleteDirectory at the top of this case then fails for every later section.
		ON_SCOPE_EXIT
		{
			if (IsLocalServiceRunning(*DataPathA))
			{
				StopLocalService(*DataPathA);
			}
		};

		uint32 PidA = 0;
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DataPathA;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = TestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			CHECK(ScopeZenService.GetInstance().IsServiceReady());
			PidA = ReadLockFilePid(DataPathA);
			CHECK(PidA != 0);
		}

		// The instance for data path A stays running after the scope. Launching on the same
		// port against data path B must shut it down: zenserver refuses port collision with
		// itself, and a server left on a stale data path serves no one.
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DataPathB;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = TestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
			uint16 DetectedPort = 0;
			CHECK(ZenInstance.IsServiceReady());
			CHECK(IsLocalServiceRunning(*DataPathB, &DetectedPort));
			CHECK(DetectedPort == TestPort);
			uint32 PidB = ReadLockFilePid(DataPathB);
			CHECK(PidB != 0);
			CHECK(PidB != PidA);
			CHECK(!IsLocalServiceRunning(*DataPathA));
		}

		CHECK(StopLocalService(*DataPathB));
		CHECK(!IsLocalServiceRunning(*DataPathB));
	}

	SECTION("Effective port falls back when the desired port is taken by a foreign listener")
	{
		const uint16 TestPort = DefaultTestPort + 12;
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "PortFallback"));

		// An absent socket subsystem is a missing environment capability, not a failure of what is under
		// test, so it takes the same skip path as a socket that cannot bind. A REQUIRE would abort the
		// case and leave the sections below undiscovered.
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

		// Registered before either socket exists, so the guard covers both wherever the section stops.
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
		// Catch2 registers a sibling section only once execution reaches it, so returning from here leaves
		// the sections below undiscovered and silently skipped while the case still reports success.
		if (BlockerV4 == nullptr || BlockerV6 == nullptr)
		{
			WARN("Unable to block the desired port on both address families, skipping port fallback coverage");
		}
		else
		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DataPath;
			ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
			ZenTestAutoLaunchSettings.DesiredPort = TestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			{
				FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
				FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
				uint16 AutoLaunchedPort = ZenInstance.GetAutoLaunchedPort();
				uint16 DetectedPort = 0;
				CHECK(ZenInstance.IsServiceReady());
				CHECK(IsLocalServiceRunning(*DataPath, &DetectedPort));
				CHECK(DetectedPort == AutoLaunchedPort);
				CHECK(DetectedPort != 0);
				CHECK(DetectedPort != TestPort);
			}
			CHECK(StopLocalService(*DataPath));
			CHECK(!IsLocalServiceRunning(*DataPath));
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
		// Registered before either spawn so a failing REQUIRE below still reaps whatever started.
		// The server is stopped here too: the sponsor monitor shutting it down is the behaviour
		// under test, so if that regresses nothing else would take it off the port.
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
			if (IsLocalServiceRunning(*DataPath))
			{
				StopLocalService(*DataPath);
			}
		};

		SponsorProcA = SpawnSleeperProcess(SponsorPidA);
		REQUIRE(SponsorProcA.IsValid());
		SponsorProcB = SpawnSleeperProcess(SponsorPidB);
		REQUIRE(SponsorProcB.IsValid());

		{
			FServiceSettings ZenTestServiceSettings;
			FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
			ZenTestAutoLaunchSettings.DataPath = DataPath;
			// The sleeper is the sole initial sponsor; bLimitProcessLifetime stays false so this
			// process is deliberately not added as an owner.
			ZenTestAutoLaunchSettings.ExtraArgs = *WriteToString<128>(DefaultArgs, TEXT(" --owner-pid "), SponsorPidA);
			ZenTestAutoLaunchSettings.DesiredPort = TestPort;
			ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
			CHECK(ZenInstance.IsServiceReady());
			CHECK(IsLocalServiceRunning(*DataPath));

			uint32 AdditionalSponsors[] = { SponsorPidB };
			CHECK(ZenInstance.AddSponsorProcessIDs(MakeArrayView(AdditionalSponsors)));
		}

		// First sponsor dies while the second still runs: the server must stay up.
		// The sponsor monitor runs at 1 second cadence with one grace iteration.
		FPlatformProcess::TerminateProc(SponsorProcA);
		FPlatformProcess::WaitForProc(SponsorProcA);
		FPlatformProcess::Sleep(4.0f);
		CHECK(IsLocalServiceRunning(*DataPath));

		// Last sponsor dies: the server must shut itself down.
		FPlatformProcess::TerminateProc(SponsorProcB);
		FPlatformProcess::WaitForProc(SponsorProcB);
		CHECK(WaitForLocalServiceStopped(DataPath, 20.0));
	}

	SECTION("Ready lock file that no live server holds is ignored")
	{
		const uint16 TestPort = DefaultTestPort + 14;
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "StaleLock"));
		FString LockFilePath = FPaths::Combine(DataPath, TEXT(".lock"));

		auto WriteReadyLockFile = [&DataPath, &LockFilePath, TestPort](uint32 RecordedPid)
		{
			FCbWriter Writer;
			Writer.BeginObject();
			Writer.AddInteger(UTF8TEXTVIEW("pid"), RecordedPid);
			Writer.AddObjectId(UTF8TEXTVIEW("session_id"), FCbObjectId());
			Writer.AddInteger(UTF8TEXTVIEW("port"), int32(TestPort));
			Writer.AddBool(UTF8TEXTVIEW("ready"), true);
			Writer.AddString(UTF8TEXTVIEW("data"), DataPath);
			Writer.AddString(UTF8TEXTVIEW("executable"), TEXT("zenserver"));
			Writer.EndObject();

			IFileManager::Get().MakeDirectory(*DataPath, true);
			TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(*LockFilePath));
			REQUIRE(Ar.IsValid());
			Writer.Save(*Ar);
			Ar->Close();
		};

		uint32 DeadPid = 0;
		{
			FProcHandle ShortLived = SpawnSleeperProcess(DeadPid);
			REQUIRE(ShortLived.IsValid());
			FPlatformProcess::TerminateProc(ShortLived);
			FPlatformProcess::WaitForProc(ShortLived);
			FPlatformProcess::CloseProc(ShortLived);
		}

		WriteReadyLockFile(DeadPid);

		// A lock file that no live process holds reads back but must not present as running.
		ZenLockFileData StaleState = ZenLockFileData::ReadCbLockFile(*LockFilePath);
		CHECK(StaleState.IsValid);
		CHECK(StaleState.ProcessId == DeadPid);
		CHECK(!IsLocalServiceRunning(*DataPath));

		// Same file, recorded against a pid that is very much alive. Readiness taken from the payload
		// without proving the lock is held reads this as a running, ready server, and pid reuse puts it
		// within reach in the field rather than only under a test that plants it.
		uint32		LivePid = 0;
		FProcHandle LiveProc = SpawnSleeperProcess(LivePid);
		REQUIRE(LiveProc.IsValid());
		ON_SCOPE_EXIT
		{
			if (FPlatformProcess::IsProcRunning(LiveProc))
			{
				FPlatformProcess::TerminateProc(LiveProc);
			}
			FPlatformProcess::CloseProc(LiveProc);
		};

		WriteReadyLockFile(LivePid);
		CHECK(ZenLockFileData::ReadCbLockFile(*LockFilePath).IsReady);
		CHECK(ZenLockFileData::ReadCbLockFile(*LockFilePath).ProcessId == LivePid);
		CHECK(!IsLocalServiceRunning(*DataPath));

		FServiceSettings ZenTestServiceSettings;
		FServiceAutoLaunchSettings& ZenTestAutoLaunchSettings = ZenTestServiceSettings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
		ZenTestAutoLaunchSettings.DataPath = DataPath;
		ZenTestAutoLaunchSettings.ExtraArgs = DefaultArgs;
		ZenTestAutoLaunchSettings.DesiredPort = TestPort;
		ZenTestAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;

		{
			FScopeZenService ScopeZenService(MoveTemp(ZenTestServiceSettings));
			FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
			CHECK(ZenInstance.IsServiceReady());
			uint32 LockPid = ReadLockFilePid(DataPath);
			CHECK(LockPid != 0);
			CHECK(LockPid != DeadPid);
			CHECK(LockPid != LivePid);
		}
		CHECK(StopLocalService(*DataPath));
		CHECK(!IsLocalServiceRunning(*DataPath));
	}

	SECTION("Shared event signalling and timeout semantics")
	{
		FString EventName = *WriteToString<64>(TEXT("Zen_"), FPlatformProcess::GetCurrentProcessId(), TEXT("_UnitTestEvent"));

		{
			ZenSharedEvent Event(EventName);
			CHECK(!Event.Exists());
			REQUIRE(Event.Create());
			CHECK(Event.Exists());

			// An unsignalled event reports a retryable timeout, never a failure, and spans the timeout it
			// was given. The lower bound sits just under the requested 500ms, allowing for clock
			// granularity only: a fraction of it would accept the early return the interrupted-wait paths
			// must not produce. The upper bound tolerates a loaded machine and still catches a wait that
			// ignores its timeout.
			const double WaitStartTime = FPlatformTime::Seconds();
			CHECK(Event.Wait(500) == EZenSharedEventWaitResult::TimedOut);
			const double WaitDuration = FPlatformTime::Seconds() - WaitStartTime;
			CHECK(WaitDuration >= 0.45);
			CHECK(WaitDuration < 5.0);

			// A zero timeout is a poll and must not sleep out a slice the caller asked not to spend.
			// Measured over many polls so the bound sits far outside scheduling noise: an implementation
			// that sleeps its 10ms slice per poll needs 500ms for these, one that does not needs none.
			const int32	 ZeroTimeoutPollCount = 50;
			const double PollStartTime = FPlatformTime::Seconds();
			for (int32 PollIndex = 0; PollIndex < ZeroTimeoutPollCount; ++PollIndex)
			{
				CHECK(Event.Wait(0) == EZenSharedEventWaitResult::TimedOut);
			}
			CHECK(FPlatformTime::Seconds() - PollStartTime < 0.25);

			// A separate holder of the same name observes the signal, which is the property the
			// engine depends on when it waits for a zenserver it launched.
			ZenSharedEvent Observer(EventName);
			REQUIRE(Observer.Open());
			CHECK(Observer.Wait(0) == EZenSharedEventWaitResult::TimedOut);
			CHECK(Event.Set());
			CHECK(Observer.Wait(0) == EZenSharedEventWaitResult::Signalled);
			CHECK(Event.Wait(0) == EZenSharedEventWaitResult::Signalled);
		}

#if PLATFORM_UNIX || PLATFORM_MAC
		// A signal delivered mid-wait is not the timeout expiring. The wait resumes with the time
		// that is left, so a stream of interruptions neither shortens it nor reports TimedOut early,
		// which is what a caller polling on TimedOut would turn into a spin.
		{
			ZenSharedEvent Interrupted(*WriteToString<80>(EventName, TEXT("_Interrupted")));
			REQUIRE(Interrupted.Create());

			// SIGALRM disposition and the interval timer are process-global, so each is restored by a
			// guard registered as soon as it is changed. A REQUIRE below unwinds past plain restore
			// statements and leaves this handler installed for every later test in the binary.
			GZenTestAlarmCount.store(0);
			struct sigaction InterruptAction = {};
			InterruptAction.sa_handler = [](int) { GZenTestAlarmCount.fetch_add(1, std::memory_order_relaxed); };
			sigemptyset(&InterruptAction.sa_mask);
			// No SA_RESTART: the wait has to see EINTR for this to test anything.
			InterruptAction.sa_flags = 0;
			struct sigaction PreviousAction = {};
			REQUIRE(sigaction(SIGALRM, &InterruptAction, &PreviousAction) == 0);
			ON_SCOPE_EXIT
			{
				sigaction(SIGALRM, &PreviousAction, nullptr);
			};

			struct itimerval RepeatingTimer = {};
			RepeatingTimer.it_value.tv_usec = 50 * 1000;
			RepeatingTimer.it_interval.tv_usec = 50 * 1000;
			REQUIRE(setitimer(ITIMER_REAL, &RepeatingTimer, nullptr) == 0);
			ON_SCOPE_EXIT
			{
				struct itimerval DisarmedTimer = {};
				setitimer(ITIMER_REAL, &DisarmedTimer, nullptr);
			};

			const double					InterruptedStartTime = FPlatformTime::Seconds();
			const EZenSharedEventWaitResult InterruptedResult = Interrupted.Wait(1000);
			const double					InterruptedDuration = FPlatformTime::Seconds() - InterruptedStartTime;

			CHECK(InterruptedResult == EZenSharedEventWaitResult::TimedOut);
			CHECK(InterruptedDuration >= 0.9);
			// Without this the two checks above also pass on a run where no signal ever arrived. It is a
			// lower bound: ITIMER_REAL delivers to any thread, so a delivery is not proof that the
			// waiting thread was the one interrupted.
			CHECK(GZenTestAlarmCount.load() > 0);
		}
#endif

		ZenSharedEvent Closed(EventName);
		CHECK(!Closed.Exists());
		CHECK(!Closed.Open());
	}

	SECTION("Launched zenserver signals the startup event the engine waits on")
	{
		const uint16 TestPort = DefaultTestPort + 15;
		FString DataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataPathRoot, "StartupEvent"));
		FString ServicePath = FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zenserver"), EBuildConfiguration::Development));
		// A missing binary is a missing environment capability: it skips rather than aborting the case
		// and taking any section added below this one with it.
		if (!IFileManager::Get().FileExists(*ServicePath))
		{
			WARN("Skipping startup event coverage, no zenserver binary at " << TCHAR_TO_UTF8(*ServicePath));
		}
		else
		{
			// Pins the platform keying underneath the startup event: the name travels to zenserver as
			// --child-id, so only the derivation from name to kernel object can drift. Drift is invisible
			// to every other test here because both readiness paths still report a healthy server.
			// On Linux and Mac this pins one of two keys, not the derivation in isolation: zenserver
			// services the older semaphore key as well for any --child-id that does not end in "_v2",
			// which the engine's names do not, so a drift that lands on that key still signals. Naming
			// the event with that suffix, here and in GetStartupEventName, is what would narrow this to
			// the current derivation alone.
			FString			EventName = *WriteToString<64>(TEXT("Zen_"), FPlatformProcess::GetCurrentProcessId(), TEXT("_StartupContract"));
			ZenSharedEvent	StartupEvent(EventName);
			REQUIRE(StartupEvent.Create());

			TStringBuilder<512> Parms;
			Parms.Appendf(TEXT("--port %d --data-dir \"%s\" --child-id %s --owner-pid %d %s"),
				TestPort,
				*DataPath,
				*EventName,
				FPlatformProcess::GetCurrentProcessId(),
				*DefaultArgs);
	#if PLATFORM_MAC || PLATFORM_UNIX
			Parms.Append(TEXT(" --detach"));
	#endif

			uint32		ServerPid = 0;
			FProcHandle Proc;
			// Registered before the spawn: this section launches zenserver directly rather than through
			// FScopeZenService, so nothing else reaps it if an assertion aborts the case before the teardown
			// below, and it holds TestPort and its data dir for the rest of the process.
			ON_SCOPE_EXIT
			{
				if (Proc.IsValid())
				{
					if (FPlatformProcess::IsProcRunning(Proc))
					{
						FPlatformProcess::TerminateProc(Proc, true);
					}
					FPlatformProcess::CloseProc(Proc);
				}
			};

			Proc = FPlatformProcess::CreateProc(*ServicePath, *Parms, true, false, false, &ServerPid, 0, *FPaths::GetPath(ServicePath), nullptr);
			REQUIRE(Proc.IsValid());

			CHECK(StartupEvent.Wait(60000) == EZenSharedEventWaitResult::Signalled);

			CHECK(StopLocalService(*DataPath));
			CHECK(WaitForLocalServiceStopped(DataPath, 30.0));
		}
	}
}

#if PLATFORM_WINDOWS || PLATFORM_LINUX || PLATFORM_MAC

// True when a whole command line argument is this case's tag or its test name. argv[0] is skipped and
// substrings do not count, so an unrelated path or output file carrying the name cannot authorise the
// install the case performs.
static bool WasSystemServiceNamedOnCommandLine()
{
	auto ArgumentNamesThisCase = [](const TCHAR* Argument) -> bool {
		return (FCString::Stricmp(Argument, TEXT("[ZenSystemService]")) == 0) ||
			   (FCString::Stricmp(Argument, TEXT("Zen::ZenServerInterface::SystemService")) == 0);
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
	// /proc/self/cmdline holds the arguments NUL separated and reports a size of zero, so it is read
	// rather than sized. A command line longer than the buffer loses its tail; the truncated final
	// argument is excluded below so a lost tail can only cost the case a run, never authorise one.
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

	// A full buffer whose last byte is not the file's own NUL cut the final argument mid-way;
	// matching against that fabricated tail could authorise the case (a longer argument whose
	// prefix is the exact tag), so parse only up to the last complete argument.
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

// Installs and uninstalls a real system service and wipes DataPathRoot, so it is opt-in and never part
// of an ordinary run:
//
//   Windows   FoundationTests.exe "[ZenSystemService]"   elevated, machine-global SCM service
//   Linux     sudo FoundationTests "[ZenSystemService]"  system unit in /etc/systemd/system, and the
//                                                        engine elevates through pkexec, which prompts
//                                                        unless the session is already root
//   Mac       FoundationTests "[ZenSystemService]"       launchd agent in ~/Library/LaunchAgents, run
//                                                        as the current user, no elevation. The agent
//                                                        is bootstrapped into gui/<uid>, so this needs
//                                                        a logged-in session, not a bare ssh shell
//
// Tags cannot gate this. [.] hides a case from an unfiltered run only, any tag filter matching one of
// its tags selects it, and LLT_MODULE_TAG in TestHarness.h injects [Zen] into every case in this
// module, so FoundationTests "[Zen]" reaches this case whatever tag string is written here. Catch2
// exposes no way to ask which filter selected a case, so naming it on the command line is what
// separates "run the Zen tests" from "run this one". Checked before anything is inspected or removed.
TEST_CASE("Zen::ZenServerInterface::SystemService", "[.][ZenSystemService]")
{
	if (!WasSystemServiceNamedOnCommandLine())
	{
		WARN("Skipping system service coverage, name it explicitly to include it: FoundationTests \"[ZenSystemService]\"");
		return;
	}

	using namespace UE::Zen;
	uint16 ServiceTestPort = 8575;
	FString DefaultArgs = TEXT("--http asio");
	FString DataPathRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineSavedDir(), "ZenServerInterfaceUnitTest"));

#if PLATFORM_WINDOWS
	{
		SC_HANDLE ScmHandle = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
		if (ScmHandle == NULL)
		{
			WARN("Skipping system service coverage, requires an elevated process");
			return;
		}
		CloseServiceHandle(ScmHandle);
	}
#elif PLATFORM_LINUX
	// A systemd unit lives under /etc/systemd/system and the engine installs it through pkexec, which
	// authenticates against polkit and blocks on an agent that a test run has no way to answer.
	if (geteuid() != 0)
	{
		WARN("Skipping system service coverage, requires root: sudo FoundationTests \"[ZenSystemService]\"");
		return;
	}
#endif

	FString InTreeUtilityPath = FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zen"), EBuildConfiguration::Development));
	// Reports a utility that never launched as UtilityLaunchFailed rather than asserting: an empty output
	// would otherwise read as an answer from zen, and this runs from the teardown guard below, where a
	// throwing REQUIRE would escape a scope-guard destructor and terminate the binary.
	constexpr int32 UtilityLaunchFailed = MIN_int32;
	auto			RunZenServiceCommand = [&InTreeUtilityPath](const TCHAR* Args, FString& OutOutput) -> int32
	{
		int32	ReturnCode = -1;
		FString Errors;
		if (!FPlatformProcess::ExecProcess(*InTreeUtilityPath, Args, &ReturnCode, &OutOutput, &Errors))
		{
			return UtilityLaunchFailed;
		}
		// The guards below key on message text, so stderr is folded in: zen emitting one of them on that
		// stream instead silently skips this whole case, with the text explaining why discarded.
		if (!Errors.IsEmpty())
		{
			OutOutput.Append(Errors);
		}
		return ReturnCode;
	};

	// Never touch a zen system service that exists outside this test. This runs before anything
	// destructive: an aborted run can leave a service installed whose install and data directories live
	// under DataPathRoot, and wiping those first pulls them out from under a service this case has just
	// decided not to touch.
	{
		FString StatusOutput;
		// A non-zero return code only means "not running", which an installed but stopped
		// service also reports, so the absence of the not-installed message is what matters.
		if (RunZenServiceCommand(TEXT("service status"), StatusOutput) == UtilityLaunchFailed)
		{
			WARN("Skipping system service coverage, could not launch the in-tree zen utility");
			return;
		}
		if (!StatusOutput.Contains(TEXT("is not installed")))
		{
			WARN("Skipping system service coverage, a zen system service is already installed on this machine");
			return;
		}
	}

	IFileManager::Get().DeleteDirectory(*DataPathRoot, false, true);

	Zen::Private::SetLocalInstallPathOverride(*DataPathRoot);
	ON_SCOPE_EXIT
	{
		Zen::Private::SetLocalInstallPathOverride(TEXT(""));
	};

	// Uninstall refuses a service that is not fully stopped, and a zen build whose 'service stop' returns
	// as soon as the stop is requested leaves it in that state, so uninstall is retried until the service
	// control manager completes the stop. Shared by the teardown guard and the explicit assertions: the
	// guard runs on paths that never reach the explicit block, and a service left installed here has its
	// directories under DataPathRoot, which the next run of this case wipes.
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
			// Retrying is only useful while the stop is still completing; a utility that cannot be
			// launched will not start working within the window.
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
		// Sandboxed fallback: a failed system service install makes Initialize fall back to
		// plain auto-launch through the settings variant, which must not touch the default
		// data path.
		FServiceAutoLaunchSettings& FallbackAutoLaunchSettings = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
		FallbackAutoLaunchSettings.DataPath = ServiceDataPath;
		FallbackAutoLaunchSettings.ExtraArgs = ExtraArgs;
		FallbackAutoLaunchSettings.DesiredPort = ServiceTestPort;
		FallbackAutoLaunchSettings.InstallMode = FServiceAutoLaunchSettings::EInstallMode::Copy;
		return Settings;
	};

	auto ReadLockFilePid = [](const FString& InDataPath) -> uint32
	{
		ZenLockFileData LockState = ZenLockFileData::ReadCbLockFile(*FPaths::Combine(InDataPath, TEXT(".lock")));
		return LockState.IsValid ? LockState.ProcessId : 0;
	};

	uint32 ServicePid = 0;
	{
		FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
		FZenServiceInstance& ZenInstance = ScopeZenService.GetInstance();
		CHECK(ZenInstance.IsServiceReady());
		CHECK(IsLocalServiceRunning(*ServiceDataPath));
		ServicePid = ReadLockFilePid(ServiceDataPath);
		CHECK(ServicePid != 0);
	}

	// Same settings again: no reinstall, the same service instance is reused.
	{
		FScopeZenService ScopeZenService(MakeSystemServiceSettings(DefaultArgs));
		CHECK(ScopeZenService.GetInstance().IsServiceReady());
		CHECK(ReadLockFilePid(ServiceDataPath) == ServicePid);
	}

	// Changed args: the service is stopped, reinstalled and restarted.
	{
		FScopeZenService ScopeZenService(MakeSystemServiceSettings(*WriteToString<128>(DefaultArgs, TEXT(" --gc-interval-seconds 12345"))));
		CHECK(ScopeZenService.GetInstance().IsServiceReady());
		uint32 ReinstalledPid = ReadLockFilePid(ServiceDataPath);
		CHECK(ReinstalledPid != 0);
		CHECK(ReinstalledPid != ServicePid);
	}

	// Explicit uninstall leaves no service behind.
	{
		FString UninstallOutput;
		CHECK(StopAndUninstallService(UninstallOutput) == 0);
		FString StatusOutput;
		int32 StatusCode = RunZenServiceCommand(TEXT("service status"), StatusOutput);
		CHECK(StatusCode != 0);
		CHECK(StatusOutput.Contains(TEXT("is not installed")));
	}
}

#endif // PLATFORM_WINDOWS || PLATFORM_LINUX || PLATFORM_MAC

} // UE
#endif // WITH_EDITORONLY_DATA

#endif // WITH_LOW_LEVEL_TESTS
