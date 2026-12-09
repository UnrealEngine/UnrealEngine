// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaCloudHelpers.h"
#include "Async/Async.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UbaControllerModule.h"
#include "UbaStringConversion.h"

namespace UbaCloudHelpersPrivate
{
	static const TCHAR* ProviderPrefix = TEXT("Uba.Provider.Cloud");

	/** R5 (UbaCloudHelpers.cpp:25): the switches UBT's UBAAgentCoordinatorCloud.Init reads, so the controller is not forced
	 *  on (and RunUBT spawned) for a provider that is off: Enabled=False or MaxHelpers=0 in its section. */
	static bool SectionEnabled(const FString& Section)
	{
		bool bEnabled = true;
		int32 MaxHelpers = 8; // UbaCloudConfig's default
		if (GConfig)
		{
			GConfig->GetBool(*Section, TEXT("Enabled"), bEnabled, GEngineIni);
			GConfig->GetInt(*Section, TEXT("MaxHelpers"), MaxHelpers, GEngineIni);
		}
		FParse::Value(FCommandLine::Get(), TEXT("-UBACloudMaxHelpers="), MaxHelpers);
		return bEnabled && MaxHelpers > 0;
	}

	static FString ConfiguredSection()
	{
		TArray<FString> Providers;
		if (GConfig)
		{
			// a build machine reads BuildMachineProviders, as UBT does (Unreal.IsBuildMachine)
			GConfig->GetArray(TEXT("UbaController"), GIsBuildMachine ? TEXT("BuildMachineProviders") : TEXT("Providers"), Providers, GEngineIni);
		}
		for (const FString& Provider : Providers)
		{
			if (Provider.StartsWith(ProviderPrefix))
			{
				return SectionEnabled(Provider) ? Provider : FString();
			}
		}
		FString CommandLineProvider;
		if (FParse::Value(FCommandLine::Get(), TEXT("-UBACloudProvider="), CommandLineProvider) && !CommandLineProvider.IsEmpty())
		{
			return SectionEnabled(ProviderPrefix) ? FString(ProviderPrefix) : FString();
		}
		return FString();
	}
}

bool FUbaCloudHelpers::IsConfigured()
{
	return !UbaCloudHelpersPrivate::ConfiguredSection().IsEmpty();
}

FUbaCloudHelpers::FUbaCloudHelpers(uba::NetworkServer* InServer)
	: Server(InServer)
{
	// 32 hex characters, as UBT's UBAExecutor.CreateCrypto (a random v4 GUID; 122 random bits)
	Crypto = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
	Start();
	if (!bFailed && Process.IsValid())
	{
		PumpThread = FThread(TEXT("UbaCloudHelpers"), [this]() { Pump(); });
	}
}

FUbaCloudHelpers::~FUbaCloudHelpers()
{
	// the pump thread uses Server and the pipes: stop it before the job processor destroys the network server
	bStopPump = true;
	if (PumpThread.IsJoinable())
	{
		PumpThread.Join();
	}
	if (Process.IsValid())
	{
		Send(TEXT("quit"));
		// UBT terminates every helper before it exits (cloud API calls, up to about two minutes). R5: that wait runs on a
		// background thread that owns the process and the pipes, so an idle ShutDownUba and editor exit do not block on it
		FProcHandle Proc = Process;
		void* InRead = StdinRead;
		void* InWrite = StdinWrite;
		void* OutRead = StdoutRead;
		void* OutWrite = StdoutWrite;
		Process = FProcHandle();
		StdinRead = StdinWrite = StdoutRead = StdoutWrite = nullptr;
		Async(EAsyncExecution::Thread, [Proc, InRead, InWrite, OutRead, OutWrite]() mutable
		{
			const double Deadline = FPlatformTime::Seconds() + 120.0;
			while (FPlatformProcess::IsProcRunning(Proc) && FPlatformTime::Seconds() < Deadline)
			{
				FPlatformProcess::ReadPipe(OutRead); // keep UBT's stdout drained so its teardown lines never block it
				FPlatformProcess::Sleep(0.25f);
			}
			if (FPlatformProcess::IsProcRunning(Proc))
			{
				UE_LOGF(LogUbaController, Warning, "UbaCloud: helper provisioning did not end in time; stopping it (the next build's sweep and the helpers' own time limit remove what is left)");
				FPlatformProcess::TerminateProc(Proc, true);
			}
			FPlatformProcess::CloseProc(Proc);
			FPlatformProcess::ClosePipe(InRead, InWrite);
			FPlatformProcess::ClosePipe(OutRead, OutWrite);
		});
		return;
	}
	FPlatformProcess::ClosePipe(StdinRead, StdinWrite);
	FPlatformProcess::ClosePipe(StdoutRead, StdoutWrite);
}

void FUbaCloudHelpers::Pump()
{
	while (!bStopPump)
	{
		if (!FPlatformProcess::IsProcRunning(Process))
		{
			ReadLines();
			UE_LOGF(LogUbaController, Display, "UbaCloud: helper provisioning (UBT) exited; no more cloud helpers this session");
			return;
		}
		ReadLines();
		RetryPending();
		const int32 Target = TargetCores.load();
		if (Target >= 0 && Target != LastTarget)
		{
			LastTarget = Target;
			Send(FString::Printf(TEXT("target %d"), Target));
		}
		FPlatformProcess::Sleep(0.25f);
	}
}

void FUbaCloudHelpers::Start()
{
	const FString Section = UbaCloudHelpersPrivate::ConfiguredSection();
	const FString RunUbt = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / (PLATFORM_WINDOWS ? TEXT("Build/BatchFiles/RunUBT.bat") : TEXT("Build/BatchFiles/RunUBT.sh")));
	FString Params = FString::Printf(TEXT("-Mode=UbaCloudHelpers -Section=%s"), *Section);
	if (FPaths::IsProjectFilePathSet())
	{
		Params += FString::Printf(TEXT(" -Project=\"%s\""), *FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
	}
	// test and override switches only (never a credential): forwarded from the editor's command line
	for (const TCHAR* Switch : { TEXT("-UBACloudProvider="), TEXT("-UBACloudLoopbackHelpers="), TEXT("-UBACloudMaxHelpers="), TEXT("-UBACloudEndpoint="),
		TEXT("-UBACloudLaunchTemplate="), TEXT("-UBACloudInstallId="), TEXT("-UBACloudGcpProject="), TEXT("-UBACloudZone="),
		TEXT("-UBACloudRegion="), TEXT("-UBACloudAzureSubscription="), TEXT("-UBACloudAzureResourceGroup="), TEXT("-UBACloudHelperPort=") })
	{
		FString Value;
		if (FParse::Value(FCommandLine::Get(), Switch, Value))
		{
			Params += FString::Printf(TEXT(" %s%s"), Switch, *Value);
		}
	}
	if (!FPlatformProcess::CreatePipe(StdoutRead, StdoutWrite) || !FPlatformProcess::CreatePipe(StdinRead, StdinWrite, /*bWritePipeLocal*/ true))
	{
		UE_LOGF(LogUbaController, Warning, "UbaCloud: could not create pipes; cloud helpers disabled");
		bFailed = true;
		return;
	}
	Process = FPlatformProcess::CreateProc(*RunUbt, *Params, /*bLaunchDetached*/ false, /*bLaunchHidden*/ true, /*bLaunchReallyHidden*/ true,
		nullptr, 0, nullptr, StdoutWrite, StdinRead);
	if (!Process.IsValid())
	{
		UE_LOGF(LogUbaController, Warning, "UbaCloud: could not start %ls %ls; cloud helpers disabled", *RunUbt, *Params);
		bFailed = true;
		return;
	}
	UE_LOGF(LogUbaController, Display, "UbaCloud: helper provisioning started (%ls)", *Params);
	Send(FString::Printf(TEXT("crypto %s"), *Crypto));
}

void FUbaCloudHelpers::Send(const FString& Line)
{
	if (StdinWrite)
	{
		FPlatformProcess::WritePipe(StdinWrite, Line + TEXT("\n"));
	}
}

void FUbaCloudHelpers::ReadLines()
{
	if (!StdoutRead)
	{
		return;
	}
	Pending += FPlatformProcess::ReadPipe(StdoutRead);
	int32 NewLine;
	while (Pending.FindChar(TEXT('\n'), NewLine))
	{
		FString Line = Pending.Left(NewLine).TrimStartAndEnd();
		Pending.RightChopInline(NewLine + 1);
		TArray<FString> Words;
		Line.ParseIntoArray(Words, TEXT(" "));
		if (Words.Num() == 3 && Words[0] == TEXT("helper"))
		{
			const int32 Port = FCString::Atoi(*Words[2]);
			bool bAlreadyAnnounced = false;
			Announced.Add(FString::Printf(TEXT("%s:%d"), *Words[1], Port), &bAlreadyAnnounced);
			if (bAlreadyAnnounced || Port <= 0 || Port >= 65536)
			{
				continue; // one AddClient per helper (a second one would open a second connection to the same agent)
			}
			if (!TryAdd(Words[1], Port))
			{
				PendingHelpers.Add({ Words[1], Port, 1, FPlatformTime::Seconds() + 5.0 });
			}
		}
		else if (Line.StartsWith(TEXT("error ")))
		{
			UE_LOGF(LogUbaController, Display, "UbaCloud: %ls", *Line);
		}
		else if (Line.StartsWith(TEXT("status ")))
		{
			UE_LOGF(LogUbaController, Verbose, "UbaCloud: %ls", *Line);
		}
	}
}

bool FUbaCloudHelpers::TryAdd(const FString& Ip, int32 Port)
{
	if (NetworkServer_AddClient(Server, TCHAR_TO_UBASTRING(*Ip), (uint16)Port, TCHAR_TO_UBASTRING(*Crypto)))
	{
		HelpersAdded.fetch_add(1);
		UE_LOGF(LogUbaController, Display, "UbaCloud: helper %ls:%d added", *Ip, Port);
		Send(FString::Printf(TEXT("added %s %d"), *Ip, Port)); // R5: UBT counts it as connected only now
		return true;
	}
	return false;
}

void FUbaCloudHelpers::RetryPending()
{
	const double Now = FPlatformTime::Seconds();
	for (int32 Index = PendingHelpers.Num() - 1; Index >= 0; --Index)
	{
		FPendingHelper& Helper = PendingHelpers[Index];
		if (Now < Helper.NextTry)
		{
			continue;
		}
		if (TryAdd(Helper.Ip, Helper.Port))
		{
			PendingHelpers.RemoveAtSwap(Index);
		}
		else if (++Helper.Attempts >= 24) // about two minutes
		{
			UE_LOGF(LogUbaController, Display, "UbaCloud: helper %ls:%d could not be added after %d attempts", *Helper.Ip, Helper.Port, Helper.Attempts);
			PendingHelpers.RemoveAtSwap(Index);
		}
		else
		{
			Helper.NextTry = Now + 5.0;
		}
	}
}

void FUbaCloudHelpers::Tick(int32 InTargetCores)
{
	TargetCores = FMath::Max(0, InTargetCores); // the pump thread sends it (R5: the job loop may sleep for 100 s)
}
