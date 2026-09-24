// Copyright Epic Games, Inc. All Rights Reserved.

#include "UCHostToolset.h"

#include "../ForeignContentMount.h"
#include "../UnrealConsole.h"
#include "Commandlets/Commandlet.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreMisc.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectIterator.h"

FUCMountPluginResult UUnrealConsoleHostToolset::MountPlugin(const FString& PluginName)
{
	FUCMountPluginResult Result;
	Result.PluginName = PluginName;

	const FString Trimmed = PluginName.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		Result.Error = TEXT("Plugin name was empty.");
		return Result;
	}

	TArray<FString> Mounted;
	const bool bOk = UE::ForeignContent::TryMountPluginByName(Trimmed, Result.Error, &Mounted);
	Result.bMounted = bOk;
	Result.MountedPaths = MoveTemp(Mounted);
	return Result;
}

TArray<FString> UUnrealConsoleHostToolset::ListCommandlets()
{
	TArray<FString> Names;
	UClass* CommandletBase = UCommandlet::StaticClass();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (Class == CommandletBase)
		{
			continue;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}
		if (!Class->IsChildOf(CommandletBase))
		{
			continue;
		}
		FString Name = Class->GetName();
		if (Name.EndsWith(TEXT("Commandlet")))
		{
			Name.LeftChopInline(10, EAllowShrinking::No);
		}
		Names.Add(MoveTemp(Name));
	}
	Names.Sort();
	return Names;
}

FUCProcessInfo UUnrealConsoleHostToolset::GetProcessInfo()
{
	FUCProcessInfo Info;
	Info.Pid = (int32)FPlatformProcess::GetCurrentProcessId();
	Info.ExecutablePath = FPaths::ConvertRelativePathToFull(
		FString(FPlatformProcess::ExecutablePath()));
	Info.EngineVersion = FEngineVersion::Current().ToString();
	Info.NowUtc = FDateTime::UtcNow().ToIso8601();
	return Info;
}

FUCRunCommandletResult UUnrealConsoleHostToolset::RunCommandlet(const FString& CommandLine)
{
	// CommandLine is intentionally NOT sanitized: this is the general-purpose escape hatch that runs any
	// UCommandlet (the MCP equivalent of the -daemon's commandlet dispatch), so arbitrary engine switches
	// are the whole point. It is strictly more powerful than RunPython — RunPython's input guard is hygiene
	// for that typed convenience wrapper, not a security boundary. The MCP server binds 127.0.0.1 and the
	// entire toolset surface assumes a trusted local client; anyone who can reach it can already run any
	// commandlet (including PythonScript) and thus execute arbitrary code.
	FUCRunCommandletResult Result;

	const FString Trimmed = CommandLine.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		Result.Error = TEXT("Command line was empty.");
		return Result;
	}

	// Mirror the -daemon dispatch normalization: a bare "Foo [args]" becomes
	// "-run=Foo [args]"; anything already starting with '-' is passed through
	// unchanged so callers can hand over a full -run= line.
	FString CommandletInput = Trimmed;
	if (Trimmed[0] != TEXT('-'))
	{
		int32 SpaceIdx = INDEX_NONE;
		if (Trimmed.FindChar(TEXT(' '), SpaceIdx))
		{
			CommandletInput = FString::Printf(TEXT("-run=%s %s"),
				*Trimmed.Left(SpaceIdx), *Trimmed.Mid(SpaceIdx + 1));
		}
		else
		{
			CommandletInput = FString::Printf(TEXT("-run=%s"), *Trimmed);
		}
	}

	const double Start = FPlatformTime::Seconds();
	Result.ExitCode = FUnrealConsole::RunCommandletFromCmdLine(CommandletInput, &Result.Diagnostics);
	Result.DurationMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	Result.bOk = (Result.ExitCode == 0);

	// Match the daemon's per-run hygiene: reclaim whatever the commandlet churned
	// so this long-lived process doesn't bloat across repeated runs.
	CollectGarbage(RF_NoFlags);

	return Result;
}

FUCRunCommandletResult UUnrealConsoleHostToolset::RunPython(const FString& ScriptPath)
{
	FUCRunCommandletResult Result;

	FString NormalizedPath = ScriptPath.TrimStartAndEnd();
	if (NormalizedPath.IsEmpty())
	{
		Result.Error = TEXT("Script path was empty.");
		return Result;
	}

	// Forward slashes dodge FParse::QuotedString's backslash-escape handling, so a
	// Windows "C:\..." path survives intact. Windows accepts '/' in file paths.
	NormalizedPath.ReplaceInline(TEXT("\\"), TEXT("/"), ESearchCase::CaseSensitive);

	// ScriptPath is an externally-supplied MCP argument embedded into a quoted -Script="..." value.
	// A double-quote would close that value early and let extra command-line args inject into the
	// commandlet dispatch. A legitimate file path never contains one, so reject it outright.
	if (NormalizedPath.Contains(TEXT("\""), ESearchCase::CaseSensitive))
	{
		Result.Error = TEXT("Script path contains an invalid character (double-quote).");
		return Result;
	}

	const FString CmdLine = FString::Printf(
		TEXT("-run=PythonScript -Script=\"%s\""), *NormalizedPath);

	const double Start = FPlatformTime::Seconds();
	Result.ExitCode = FUnrealConsole::RunCommandletFromCmdLine(CmdLine, &Result.Diagnostics);
	Result.DurationMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	Result.bOk = (Result.ExitCode == 0);

	CollectGarbage(RF_NoFlags);

	return Result;
}

FUCExecConsoleCommandResult UUnrealConsoleHostToolset::ExecConsoleCommand(const FString& Command)
{
	FUCExecConsoleCommandResult Result;

	const FString Trimmed = Command.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		Result.Error = TEXT("Console command was empty.");
		return Result;
	}
	Result.Command = Trimmed;

	// Capture whatever the command prints (CVar value reports, command output) so it comes back in the
	// reply instead of only landing in the log.
	FStringOutputDevice Capture;
	Capture.SetAutoEmitLineTerminator(true);

	// Headless dispatch, mirroring MultiUserServer's console executor: the console manager handles CVars
	// and FAutoConsoleCommand-style commands; self-registered execs catch the rest. There is no World and
	// no live GEngine to route through during the -mcp idle loop, so this is the full path that's reachable.
	UWorld* World = nullptr;
	bool bHandled = IConsoleManager::Get().ProcessUserConsoleInput(*Trimmed, Capture, World);
	if (!bHandled)
	{
		bHandled |= FSelfRegisteringExec::StaticExec(World, *Trimmed, Capture);
	}

	Result.bHandled = bHandled;
	Result.Output = MoveTemp(Capture);
	Result.bOk = true;
	return Result;
}

FUCShutdownResult UUnrealConsoleHostToolset::Shutdown()
{
	FUCShutdownResult Result;
	UE_LOGF(LogUnrealConsole, Display, "Shutdown requested via MCP; exiting after this reply.");
	// The -mcp idle loop (RunMcpIdle) polls IsEngineExitRequested() each tick and returns,
	// which runs normal teardown and drops the sentinel marker.
	RequestEngineExit(TEXT("UnrealConsole MCP Shutdown tool"));
	Result.bOk = true;
	Result.Message = TEXT("Engine exit requested; process will terminate momentarily.");
	return Result;
}

bool UUnrealConsoleHostToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
