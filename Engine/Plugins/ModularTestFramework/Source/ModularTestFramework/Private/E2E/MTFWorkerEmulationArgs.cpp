// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFWorkerEmulationArgs.h"

#include "E2E/MTFE2ELog.h"
#include "E2E/MTFWorkerLaunchTestHook.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace UE::MTF::E2E
{
	FString BuildWorkerFrameCapArgs(const FString& Value)
	{
		// 0 adds no argument: the project's or suite's own t.MaxFPS stays, it does not force an uncapped worker
		const float FrameCap = FCString::Atof(*Value);
		if (Value.IsNumeric() && FrameCap == 0.0f)
		{
			return FString();
		}

		if (!Value.IsNumeric() || FrameCap < 1.0f || FrameCap > 1000.0f)
		{
			UE_LOGF(LogMTFE2EProc, Warning, "Worker frame cap '%ls' isn't a number from 1 to 1000 (0 for none); no cap passed", *Value);
			return FString();
		}

		// A SystemSettings cvar rather than -ExecCmds=, which a suite or project may already use (only one is read). t.MaxFPS also overrides a dedicated server's NetServerMaxTickRate.
		return FString::Printf(TEXT(" -ini:Engine:[SystemSettings]:t.MaxFPS=%ls"), *FString::SanitizeFloat(FrameCap, 0));
	}

	FString BuildWorkerNetEmulationArgs(const FString& Value)
	{
		TArray<FString> Settings;
		Value.ParseIntoArrayWS(Settings);

		FString Args;
		for (const FString& Setting : Settings)
		{
			const FString Trimmed = Setting.StartsWith(TEXT("-")) ? Setting.RightChop(1) : Setting;

			// Only the engine's Pkt* net emulation settings, written as Name=Value
			const int32 EqualsIndex = Trimmed.Find(TEXT("="));
			const bool bIsPktSetting = Trimmed.StartsWith(TEXT("Pkt"), ESearchCase::CaseSensitive);
			const bool bHasValue = EqualsIndex > 0 && EqualsIndex < (Trimmed.Len() - 1);
			const bool bHasNumericValue = bHasValue && Trimmed.Mid(EqualsIndex + 1).IsNumeric();
			if (!bIsPktSetting || !bHasNumericValue || Trimmed.Contains(TEXT("\"")))
			{
				UE_LOGF(LogMTFE2EProc, Warning, "Worker net emulation setting '%ls' isn't a PktName=Number setting (e.g. PktLag=100); skipped", *Setting);
				continue;
			}

			Args += FString::Printf(TEXT(" -%ls"), *Trimmed);
		}

		return Args;
	}

	FString BuildWorkerEmulationArgs(bool bServer, const TCHAR* CommandLine)
	{
		bool bEnabled = true;
		FParse::Bool(CommandLine, TEXT("MTF.E2E.WorkerEmulationArgs="), bEnabled);
		if (!bEnabled)
		{
			return FString();
		}

		const TCHAR* const FrameCapKey = bServer ? TEXT("MTF.E2E.ServerWorkerFrameCap=") : TEXT("MTF.E2E.ClientWorkerFrameCap=");
		const TCHAR* const NetEmulationKey = bServer ? TEXT("MTF.E2E.ServerWorkerNetEmulation=") : TEXT("MTF.E2E.ClientWorkerNetEmulation=");

		FString Args;

		FString FrameCap;
		if (FParse::Value(CommandLine, FrameCapKey, FrameCap, /*bShouldStopOnSeparator=*/ false))
		{
			Args += BuildWorkerFrameCapArgs(FrameCap);
		}

		FString NetEmulation;
		if (FParse::Value(CommandLine, NetEmulationKey, NetEmulation, /*bShouldStopOnSeparator=*/ false))
		{
			Args += BuildWorkerNetEmulationArgs(NetEmulation);
		}

		return Args;
	}

	FGuid FoldWorkerEmulationIntoConfigGuid(const FGuid& ConfigGuid)
	{
		const FString ServerArgs = BuildWorkerEmulationArgs(/*bServer=*/ true, FCommandLine::Get());
		const FString ClientArgs = BuildWorkerEmulationArgs(/*bServer=*/ false, FCommandLine::Get());
		if (ServerArgs.IsEmpty() && ClientArgs.IsEmpty())
		{
			return ConfigGuid;
		}

		return FGuid::NewDeterministicGuid(FString::Printf(TEXT("%ls|serveremulation=%ls|clientemulation=%ls"), *ConfigGuid.ToString(EGuidFormats::DigitsWithHyphens), *ServerArgs, *ClientArgs));
	}

#if !UE_BUILD_SHIPPING
	FString BuildWorkerEmulationArgsForTest(bool bServer, const FString& CommandLine)
	{
		return BuildWorkerEmulationArgs(bServer, *CommandLine);
	}

	FString BuildWorkerFrameCapArgsForTest(const FString& Value)
	{
		return BuildWorkerFrameCapArgs(Value);
	}

	FString BuildWorkerNetEmulationArgsForTest(const FString& Value)
	{
		return BuildWorkerNetEmulationArgs(Value);
	}

	float ParseWorkerFrameCapForTest(const FString& CommandLine)
	{
		return ParseWorkerFrameCap(*CommandLine);
	}
#endif

	float ParseWorkerFrameCap(const TCHAR* CommandLine)
	{
		// The config applies -ini: args in order, so the last one is the value in effect
		FString LastValue;
		FString Value;
		const TCHAR* Cursor = CommandLine;
		while (Cursor != nullptr && FParse::Value(Cursor, TEXT("ini:Engine:[SystemSettings]:t.MaxFPS="), Value, /*bShouldStopOnSeparator=*/ false, &Cursor))
		{
			// A comma-joined -ini: list carries more settings after the value
			const int32 CommaIndex = Value.Find(TEXT(","));
			LastValue = (CommaIndex == INDEX_NONE) ? Value : Value.Left(CommaIndex);
		}

		const float FrameCap = FCString::Atof(*LastValue);
		return (LastValue.IsNumeric() && FrameCap >= 1.0f && FrameCap <= 1000.0f) ? FrameCap : 0.0f;
	}

	void ApplyClientWorkerFrameCap()
	{
		// Only client workers: their lines carry the client index. A dedicated server never applies the user's frame rate limit, so its t.MaxFPS stays as launched.
		int32 ClientIndex = 0;
		const bool bIsClientWorker = !IsRunningDedicatedServer() && FParse::Value(FCommandLine::Get(), TEXT("MTF.E2EWorker.Index="), ClientIndex);
		if (!bIsClientWorker)
		{
			return;
		}

		const float FrameCap = ParseWorkerFrameCap(FCommandLine::Get());
		if (FrameCap <= 0.0f)
		{
			return;
		}

		// Not saved: the worker's user settings file is not touched.
		if (UGameUserSettings* const UserSettings = (GEngine != nullptr) ? GEngine->GetGameUserSettings() : nullptr)
		{
			UserSettings->SetFrameRateLimit(FrameCap);
		}

		if (IConsoleVariable* const MaxFPS = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
		{
			MaxFPS->Set(FrameCap, ECVF_SetByCode);
		}

		UE_LOGF(LogMTFE2EProc, Log, "Client worker %d: frame cap %.1f kept after engine init", ClientIndex, static_cast<double>(FrameCap));
	}
}
