// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugCommands.h"

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IO/Http/Client.h"
#include "IO/IoBuffer.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStoreOnDemand.h"
#include "LatencyTesting.h"
#include "Misc/AssertionMacros.h"
#include "Misc/ConfigCacheIni.h"
#include "OnDemandHostGroupRegistry.h"
#include "OnDemandIoStore.h"
#include "OnDemandContentInstaller.h"
#include "OnDemandContentInstallReplay.h"
#include "String/Numeric.h"

#if !UE_BUILD_SHIPPING

namespace UE::IoStore
{

FOnDemandDebugCommands::FOnDemandDebugCommands(FOnDemandIoStore* InOnDemandIoStore)
	: OnDemandIoStore(InOnDemandIoStore)
{
	check(InOnDemandIoStore != nullptr);

	BindConsoleCommands();
}

FOnDemandDebugCommands::~FOnDemandDebugCommands()
{
	UnbindConsoleCommands();
}

void FOnDemandDebugCommands::BindConsoleCommands()
{
#if !NO_CVARS
	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("iax.InvokeHttpFailure"),
			TEXT("Marks all existing iax http connections as failed and forces them to try to reconnect"),
			FConsoleCommandDelegate::CreateLambda([this]()
				{
					UE_LOGF(LogIas, Display, "User invoked http error via 'iax.InvokeHttpFailure'");
					FOnDemandHostGroupRegistry::Get().DisconnectAll();
				}),
			ECVF_Default)
	);

	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("ias.RunRequestTest"),
			TEXT("[optional Number of requests to make] Creates a number of requests for chunks that can be found in that IAS system"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FOnDemandDebugCommands::RunRequestTest),
			ECVF_Default));

	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("iax.RunLatencyTests"),
			TEXT("Runs a latency test for every url in every active hostgroup"),
			FConsoleCommandDelegate::CreateRaw(this, &FOnDemandDebugCommands::RunLatencyTests),
			ECVF_Default));

	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("iax.RunBandwidthTest"),
			TEXT("[optional Http1|Http2] Measures download bandwidth with the IAX http client using the same data as the bandwidth measurement tool. Defaults to Http2"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FOnDemandDebugCommands::RunBandwidthTest),
			ECVF_Default));

#if UE_ONDEMAND_INSTALL_REPLAY_ENABLED
	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("iad.RecordReplayStop"),
			TEXT("[optional Filename] Stops recording the install replay and saves it to disk"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FOnDemandDebugCommands::RecordReplayStop),
			ECVF_Default));
#endif

	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("iax.DumpMountedContainersToLog"),
			TEXT("Writes a list of all currently mounted OnDemand containers to the log"),
			FConsoleCommandDelegate::CreateRaw(this, &FOnDemandDebugCommands::DumpMountedContainersToLog),
			ECVF_Default));

#endif // !NO_CVARS
}

void FOnDemandDebugCommands::UnbindConsoleCommands()
{
	for (IConsoleCommand* Cmd : DynamicConsoleCommands)
	{
		IConsoleManager::Get().UnregisterConsoleObject(Cmd);
	}
}

void FOnDemandDebugCommands::RunRequestTest(const TArray<FString>& Args) const
{
	int32 NumToRequest = -1;
	const float CancelWaitTime = 5.0f;
	bool bCancelRequests = false;
	bool bQuitAfterTest = false;


	for (const FString& Arg : Args)
	{
		if (UE::String::IsNumeric(Arg))
		{
			if (NumToRequest != -1)
			{
				UE_LOGF(LogIas, Error, "Too many numeric args for 'ias.RunRequestTest'");
				return;
			}

			int32 ArgValue = TCString<TCHAR>::Atoi(*Arg);
			NumToRequest = ArgValue > 0 ? ArgValue : MAX_int32;
		}
		else if (Arg == "Cancel")
		{
			bCancelRequests = true;
		}
		else if (Arg == "Quit")
		{
			bQuitAfterTest = true;
		}
		else
		{
			UE_LOGF(LogIas, Error, "Unknown arg '%ls' for 'ias.RunRequestTest'", *Arg);
			return;
		}
	}

	// Set number of requests if it was not provided as an arg
	NumToRequest = NumToRequest == -1 ? 1000 : NumToRequest;

	TArray<FIoChunkId> RequestIds = OnDemandIoStore->DebugFindStreamingChunkIds(NumToRequest);

	UE_LOGF(LogIas, Display, "Running IAS Request Test with %d requests...", RequestIds.Num());

	TArray<FIoRequest> Requests;

	FIoBatch IoBatch;
	uint64 TotalDownloadSize = 0;
	for (const FIoChunkId& Id : RequestIds)
	{
		FIoRequest Request = IoBatch.Read(Id, FIoReadOptions(), IoDispatcherPriority_Medium);
		Requests.Emplace(MoveTemp(Request));

		TotalDownloadSize += OnDemandIoStore->GetStreamingChunkInfo(Id).EncodedSize();
	}

	const double StartTime = FPlatformTime::Seconds();

	IoBatch.IssueWithCallback([StartTime, TotalDownloadSize, bQuitAfterTest]()
		{
			const double TotalTime = FPlatformTime::Seconds() - StartTime;
			const double DataSizeMiB = static_cast<double>(TotalDownloadSize) / (1024.0 * 1024.0);
			const double DataRate = TotalTime > 0.0 ? DataSizeMiB / TotalTime : 0.0;

			UE_LOGF(LogIas, Display, "IAS Request Test downloaded %.2f(MiB) in %.3f(s) %.3f(MiB/s)", DataSizeMiB, TotalTime, DataRate);

			if (bQuitAfterTest)
			{
				UE_LOGF(LogIas, Display, "Quitting now that the request batch has completed");
				FPlatformMisc::RequestExitWithStatus(false, 0);
			}
		});

	if (bCancelRequests)
	{
		UE_LOGF(LogIas, Display, "Requests will be canceled in %f seconds", CancelWaitTime);

		FTSTicker::GetCoreTicker().AddTicker(TEXT("IASDebugCancel"), CancelWaitTime, [Requests = MoveTemp(Requests)](float DeltaTime) mutable
			{
				for (FIoRequest& Request : Requests)
				{
					Request.Cancel();
				}

				UE_LOGF(LogIas, Display, "Canceled all requests!");
				return false;
			});
	}

	UE_CLOGF(bQuitAfterTest, LogIas, Display, "Process will quit once the requests have been completed");
}

void FOnDemandDebugCommands::RunLatencyTests() const
{
	UE::Tasks::Launch(UE_SOURCE_LOCATION, []()
	{
		bool bLoggedHostGroup = false;

		FOnDemandHostGroupRegistry::Get().ForEachHostGroup([&bLoggedHostGroup](TConstArrayView<FName> Names, const FOnDemandHostGroup& HostGroup)
		{
			bLoggedHostGroup = true;

			TStringBuilder<256> JoinedNames;
			JoinedNames.Join(Names, TEXT(", "));

			UE_LOGF(LogIas, Log, "--------------------------------------------------------------------------------");
			UE_LOGF(LogIas, Log, "Testing Hostgroup '%ls':", JoinedNames.ToString());

			const FAnsiString TestPath = HostGroup.GetTestPath();
			for (const FAnsiString& Url : HostGroup.GetUrls())
			{
				ConnectionTest(Url, TestPath, 0);
			}
		});

		UE_CLOGF(bLoggedHostGroup, LogIas, Log, "--------------------------------------------------------------------------------");
	});
}

void FOnDemandDebugCommands::RunBandwidthTest(const TArray<FString>& Args) const
{
	bool bUseHttp2 = true;
	for (const FString& Arg : Args)
	{
		if (Arg == TEXT("Http1"))
		{
			bUseHttp2 = false;
		}
		else if (Arg == TEXT("Http2"))
		{
			bUseHttp2 = true;
		}
		else
		{
			UE_LOGF(LogIas, Error, "Unknown arg '%ls' for 'iax.RunBandwidthTest'", *Arg);
			return;
		}
	}

	/** Use the same settings as UDownlinkBandwidthMeasurementToolSubsystem so that the results can be compared */
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	const IConsoleVariable* RequestCountCVar = ConsoleManager.FindConsoleVariable(TEXT("net.BWMT.RequestCount"));
	const IConsoleVariable* MeasurementTimeCVar = ConsoleManager.FindConsoleVariable(TEXT("net.BWMT.MeasurementTime"));
	const IConsoleVariable* WarmupPeriodCVar = ConsoleManager.FindConsoleVariable(TEXT("net.BWMT.WarmupPeriod"));
	const IConsoleVariable* MeasurementUrlCVar = ConsoleManager.FindConsoleVariable(TEXT("net.BWMT.MeasurementURL"));
	if (RequestCountCVar == nullptr || MeasurementTimeCVar == nullptr || WarmupPeriodCVar == nullptr || MeasurementUrlCVar == nullptr)
	{
		UE_LOGF(LogIas, Error, "Bandwidth test could not find the net.BWMT cvars, the DownlinkBandwidthMeasurementTool module is not loaded");
		return;
	}

	const int32 RequestCount = RequestCountCVar->GetInt();
	const double TimeLimitSeconds = MeasurementTimeCVar->GetFloat();
	const double WarmupSeconds = WarmupPeriodCVar->GetFloat();

	/** The subsystem only copies the url from the config to the cvar when it initializes */
	FString MeasurementUrl = MeasurementUrlCVar->GetString();
	if (MeasurementUrl.IsEmpty())
	{
		GConfig->GetString(TEXT("BandwidthMeasurementTool"), TEXT("MeasurementUrl"), MeasurementUrl, GEngineIni);
	}

	if (RequestCount <= 0 || MeasurementUrl.IsEmpty())
	{
		UE_LOGF(LogIas, Error, "Bandwidth test has nothing to run (net.BWMT.RequestCount=%d, url='%ls')", RequestCount, *MeasurementUrl);
		return;
	}

	/** Every request is sent before the loop is ticked, so each one needs its own ticket and, for Http1, its own connection */
	if (RequestCount > int32(HTTP::FEventLoop::MaxActiveTickets))
	{
		UE_LOGF(LogIas, Error, "Bandwidth test supports at most %u requests (net.BWMT.RequestCount=%d)", HTTP::FEventLoop::MaxActiveTickets, RequestCount);
		return;
	}

	UE::Tasks::Launch(UE_SOURCE_LOCATION, [bUseHttp2, RequestCount, TimeLimitSeconds, WarmupSeconds, Url = FAnsiString(*MeasurementUrl)]()
	{
		using namespace HTTP;

		const char* HttpVersionName = bUseHttp2 ? "HTTP/2" : "HTTP/1.1";

		FConnectionPool::FParams PoolParams;
		const int32 PathOffset = PoolParams.SetHostFromUrl(Url);
		if (PathOffset <= 0)
		{
			UE_LOGF(LogIas, Error, "Bandwidth test failed to parse the url");
			return;
		}

		if (bUseHttp2)
		{
			PoolParams.HttpVersion = EHttpVersion::Two;
			PoolParams.ConnectionCount = 1;
			PoolParams.MaxInflight = uint8(FEventLoop::MaxActiveTickets);
		}
		else
		{
			/** One request per connection, matching what curl does for UDownlinkBandwidthMeasurementToolSubsystem */
			PoolParams.HttpVersion = EHttpVersion::One;
			PoolParams.ConnectionCount = uint16(RequestCount);
			PoolParams.MaxInflight = 1;
		}

		FConnectionPool Pool(PoolParams);
		if (!Pool.Resolve())
		{
			UE_LOGF(LogIas, Error, "Bandwidth test failed to resolve the host");
			return;
		}

		TAnsiStringBuilder<512> ConnectionDesc;
		Pool.Describe(ConnectionDesc);

		UE_LOGF(LogIas, Display, "Running IAX bandwidth test (%hs) with %d requests to '%hs' for up to %.1f(s) after a %.1f(s) warmup on %hs",
			HttpVersionName, RequestCount, *Url, TimeLimitSeconds, WarmupSeconds, ConnectionDesc.ToString());

		struct FRequestResult
		{
			FIoBuffer Body;
			const char* ErrorReason = nullptr;
			double EndTime = 0.0;
			FTicket Ticket = 0;
			uint32 StatusCode = 0;
			bool bCompleted = false;
			bool bCancelled = false;
		};

		TArray<FRequestResult> Results;
		Results.SetNum(RequestCount);

		const FAnsiStringView Path = FAnsiStringView(Url).Mid(PathOffset);

		FEventLoop Loop;
		const double StartTime = FPlatformTime::Seconds();

		for (int32 Index = 0; Index < RequestCount; ++Index)
		{
			FRequest Request = Loop.Get(Path, Pool);
			Results[Index].Ticket = Loop.Send(MoveTemp(Request), [&Results](const FTicketStatus& Status)
				{
					FRequestResult& Result = Results[int32(Status.GetParam())];

					switch (Status.GetId())
					{
					case FTicketStatus::EId::Response:
					{
						FResponse& Response = Status.GetResponse();
						Result.StatusCode = Response.GetStatusCode();
						Response.SetDestination(&Result.Body);
						break;
					}

					case FTicketStatus::EId::Content:
					{
						if (Status.IsComplete())
						{
							Result.bCompleted = true;
							Result.EndTime = FPlatformTime::Seconds();
						}
						break;
					}

					case FTicketStatus::EId::Cancelled:
					{
						Result.bCancelled = true;
						Result.EndTime = FPlatformTime::Seconds();
						break;
					}

					case FTicketStatus::EId::Error:
					{
						Result.ErrorReason = Status.GetError().Reason;
						Result.EndTime = FPlatformTime::Seconds();
						break;
					}
					}
				}, UPTRINT(Index));
		}

		/** Like the subsystem, data received during the warmup is not measured and the time limit starts after the warmup */
		double MeasurementStartTime = WarmupSeconds > 0.0 ? 0.0 : StartTime;
		uint32 WarmupRecvKiB = 0;
		bool bTimedOut = false;
		while (Loop.Tick(0) != 0)
		{
			const double CurrentTime = FPlatformTime::Seconds();
			if (MeasurementStartTime == 0.0)
			{
				if (CurrentTime - StartTime >= WarmupSeconds)
				{
					FLoopPerf WarmupPerf;
					Loop.SamplePerf(WarmupPerf);
					WarmupRecvKiB = WarmupPerf.GetTotalRecvKiB();
					MeasurementStartTime = CurrentTime;
				}
			}
			else if (CurrentTime - MeasurementStartTime >= TimeLimitSeconds)
			{
				bTimedOut = true;
				break;
			}
		}

		const double EndTime = FPlatformTime::Seconds();
		const double TotalTime = EndTime - StartTime;
		const double MeasuredTime = MeasurementStartTime > 0.0 ? EndTime - MeasurementStartTime : 0.0;

		FLoopPerf Perf;
		Loop.SamplePerf(Perf);

		if (bTimedOut)
		{
			for (const FRequestResult& Result : Results)
			{
				if (!Result.bCompleted && Result.ErrorReason == nullptr)
				{
					Loop.Cancel(Result.Ticket);
				}
			}

			while (Loop.Tick(100) != 0)
			{
				// Flush the cancellations so the sink is not called after Results goes out of scope
			}
		}

		for (int32 Index = 0; Index < RequestCount; ++Index)
		{
			const FRequestResult& Result = Results[Index];
			const double RequestTime = Result.EndTime > 0.0 ? Result.EndTime - StartTime : TotalTime;

			if (Result.ErrorReason != nullptr)
			{
				UE_LOGF(LogIas, Display, "  Request %d: error '%hs' after %.3f(s)", Index, Result.ErrorReason, RequestTime);
			}
			else if (Result.bCompleted)
			{
				UE_LOGF(LogIas, Display, "  Request %d: HTTP %u, completed %llu bytes in %.3f(s)", Index, Result.StatusCode, Result.Body.GetSize(), RequestTime);
			}
			else
			{
				UE_LOGF(LogIas, Display, "  Request %d: HTTP %u, cancelled at the time limit after %.3f(s)", Index, Result.StatusCode, RequestTime);
			}
		}

		const uint64 MeasuredBytes = MeasurementStartTime > 0.0 ? uint64(Perf.GetTotalRecvKiB() - WarmupRecvKiB) << 10 : 0;
		const double DataSizeMiB = double(MeasuredBytes) / (1024.0 * 1024.0);
		const double BytesPerSecond = MeasuredTime > 0.0 ? double(MeasuredBytes) / MeasuredTime : 0.0;

		UE_LOGF(LogIas, Display, "IAX bandwidth test (%hs) %ls: received %.2f(MiB) in %.3f(s) %.3f(MiB/s) %.0f(Bps) %.0f(Kbit/s)",
			HttpVersionName, bTimedOut ? TEXT("hit the time limit") : TEXT("completed"),
			DataSizeMiB, MeasuredTime, BytesPerSecond / (1024.0 * 1024.0), BytesPerSecond, (BytesPerSecond * 8.0) / 1000.0);

		UE_LOGF(LogIas, Display, "IAX bandwidth test (%hs) TTFB %u(ms) RTT %u(ms) recent %u(KiB/s)",
			HttpVersionName, Perf.GetTimeToFirstByteMs(), Perf.GetRoundTripTimeMs(), Perf.GetRecvKiBps());
	});
}

#if UE_ONDEMAND_INSTALL_REPLAY_ENABLED
void FOnDemandDebugCommands::RecordReplayStop(const TArray<FString>& Args)
{
	FOnDemandContentInstallReplayRecorder::StopAndSave(Args.Num() > 0 ? Args[0] : FString());
}
#endif

void FOnDemandDebugCommands::DumpMountedContainersToLog()
{
	OnDemandIoStore->DumpMountedContainersToLog();
}

} // namespace UE::IoStore

#endif // !UE_BUILD_SHIPPING
