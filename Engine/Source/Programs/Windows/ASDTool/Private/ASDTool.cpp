// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/LowLevelMemTracker.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProjectUtilities.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Commands/ASDToolCommands.h"
#include "Compile/DDCCacheKey.h"
#include "Setup/CompileInputs.h"

// Defined to 1 by the AgilitySDK module only when building against the preview SDK.
#ifndef D3D12_SUPPORTS_PARTIAL_PROGRAMS
#define D3D12_SUPPORTS_PARTIAL_PROGRAMS 0
#endif

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
// The D3D12 loader reads the D3D12SDKVersion / D3D12SDKPath exports from the .exe module only, so
// this must live in the program's main TU, not a linked static library. It only affects devices
// created through the system d3d12.dll, i.e. the FPSODebugCompiler validation device; without it
// that device binds the OS runtime, which does not know the partial-program subobjects. SODB
// generation and IHV compilation load the Agility SDK binaries directly and do not depend on it.
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include "UnrealAgilitySDKLink.inl"
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"
#endif // D3D12_SUPPORTS_PARTIAL_PROGRAMS

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

DEFINE_LOG_CATEGORY(LogASDTool);

// These macros are not properly defined by UBT for engine programs
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_PROGRAM_MODULE(ASDTool, "ASDTool");

// Returns true for commands that should stay silent on the happy path. These are spawned-child
// workers where 128+ concurrent log lines would drown the dispatcher's output.
static bool IsSilentChildCommand(const TCHAR* Command)
{
	return !FCString::Stricmp(Command, TEXT("compileworker"));
}

//--------------------------------------------------------------------------------------------------
// ParseAppIdentity -- parse application identity from the command line once and thread it
// through all producer commands. Falls back to ASDCore defaults for unspecified fields.
//--------------------------------------------------------------------------------------------------
static ASDCore::FApplicationDesc ParseAppIdentity(const TCHAR* CmdLine)
{
	ASDCore::FApplicationDesc Desc;
	FParse::Value(CmdLine, TEXT("-Name="),        Desc.AppName);
	FParse::Value(CmdLine, TEXT("-ExeFilename="), Desc.ExeFilename);
	FParse::Value(CmdLine, TEXT("-ExePath="),     Desc.ExePath);
	FParse::Value(CmdLine, TEXT("-Engine="),      Desc.EngineName);

	if (Desc.EngineName.IsEmpty())
	{
		Desc.EngineName = ASDCore::GetDefaultEngineName();
	}
	Desc.AppVersion    = ASDCore::GetDefaultAppVersion();
	Desc.EngineVersion = ASDCore::GetDefaultEngineVersion();

	return Desc;
}

/** Bump when version file fields are removed or change meaning. */
static constexpr int32 VersionFileSchemaVersion = 1;

// version -Output=<file>: the backend reads toolCompileId on every tick; a promoted tool with a
// different id makes every group's CompileInputsId stale. The other fields are informational.
// Written to a file because engine init already logs to stdout.
static int32 WriteVersion()
{
	const TCHAR* CmdLine = FCommandLine::Get();
	if (FParse::Param(CmdLine, TEXT("help")))
	{
		UE_LOGF(LogASDTool, Display, "version: write this tool's compile identity as JSON");
		UE_LOGF(LogASDTool, Display, "    -Output=<file>    Destination file (required). Replaced only on success.");
		return 0;
	}

	// No separator stop: an unquoted path may contain ',' or ')'. A value starting with '-' or '/' is
	// the next switch, left over from an empty -Output=.
	FString OutputPath;
	if (!FParse::Value(CmdLine, TEXT("-Output="), OutputPath, false) || OutputPath.IsEmpty()
		|| OutputPath.StartsWith(TEXT("-")) || OutputPath.StartsWith(TEXT("/")))
	{
		UE_LOGF(LogASDTool, Error, "version: -Output=<file> is required");
		return 1;
	}

	IFileManager& FileManager = IFileManager::Get();

	ASDTool::FToolCompileIdentity Identity;
	FString Error;
	if (!ASDTool::GetToolCompileIdentity(Identity, Error))
	{
		UE_LOGF(LogASDTool, Error, "version: %ls", *Error);
		return 1;
	}

	const FString ToolCompileId = LexToString(ASDTool::ComputeToolCompileId(Identity));

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schemaVersion"), VersionFileSchemaVersion);
	Root->SetStringField(TEXT("toolCompileId"), ToolCompileId);
	Root->SetNumberField(TEXT("compileInputsSchemeVersion"), Identity.SchemeVersion);
	Root->SetNumberField(TEXT("compileFormatVersion"), Identity.FormatVersion);
	Root->SetStringField(TEXT("compilerDllHash"), LexToString(Identity.CompilerDllHash));
	Root->SetNumberField(TEXT("cacheFormatVersion"), ASDTool::GetASDCacheFormatVersion());
	Root->SetStringField(TEXT("agilitySdkVersion"), TEXT(AGILITY_SDK_VERSION_STRING));
	Root->SetNumberField(TEXT("changelist"), FEngineVersion::Current().GetChangelist());
	Root->SetStringField(TEXT("branch"), FApp::GetBranchName());

	FString OutputString;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		UE_LOGF(LogASDTool, Error, "version: failed to serialize the version JSON");
		return 1;
	}

	// Written to a unique sibling temp file and moved, so a reader never sees a partial or missing file.
	const FString TempPath = FString::Printf(TEXT("%s.%s.tmp"), *OutputPath, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!FFileHelper::SaveStringToFile(OutputString, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !FileManager.Move(*OutputPath, *TempPath, true, true))
	{
		FileManager.Delete(*TempPath, false, true);
		UE_LOGF(LogASDTool, Error, "version: failed to write %ls", *OutputPath);
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "version: toolCompileId %ls written to %ls", *ToolCompileId, *OutputPath);
	return 0;
}

int32 ASDMain()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ASDMain);
	const TCHAR* CmdLine = FCommandLine::Get();

	// Parse command - first argument after the exe
	TArray<FString> Tokens;
	TArray<FString> Switches;
	FCommandLine::Parse(CmdLine, Tokens, Switches);

	if (Tokens.Num() < 1)
	{
		UE_LOGF(LogASDTool, Display, "ASDTool - Advanced Shader Delivery Tool");
		UE_LOGF(LogASDTool, Display, "");
		UE_LOGF(LogASDTool, Display, "Usage: ASDTool <command> [options]");
		UE_LOGF(LogASDTool, Display, "");
		UE_LOGF(LogASDTool, Display, "Commands:");
		UE_LOGF(LogASDTool, Display, "  generatesodb      Generate State Object Database (.sodb) for compute and graphics shaders");
		UE_LOGF(LogASDTool, Display, "  setupcompilejobs  Discover plugins + adapters, apply compile profile, write a compile job list");
		UE_LOGF(LogASDTool, Display, "  compilepsdbs      Compile PSDBs from discovery arguments or a job list");
		UE_LOGF(LogASDTool, Display, "  compilepso        Compile a single PSO from a job's SODB in-process (debug repro tool)");
		UE_LOGF(LogASDTool, Display, "  registerpsdbs     Register PSDBs with the D3D12 shader cache runtime");
		UE_LOGF(LogASDTool, Display, "  downloadpsdb      Detect local GPU adapter, download matching PSDB from a staged build");
		UE_LOGF(LogASDTool, Display, "  downloadmanifest  Download and validate a public PSDB manifest");
		UE_LOGF(LogASDTool, Display, "  uploadpsdbs       Upload manifest and PSDB files to S3");
		UE_LOGF(LogASDTool, Display, "  version           Write the tool's compile identity as JSON (-Output=<file>)");
		UE_LOGF(LogASDTool, Display, "");
		UE_LOGF(LogASDTool, Display, "Use 'ASDTool <command> -help' for more information on a specific command.");
		// compileworker is intentionally undocumented -- it's the spawned-child compile
		// loop, only invoked by the compilepsdbs dispatcher (local) and UBA dispatch.
		return 1;
	}

	const TCHAR* Command = *Tokens[0];
	int32 RetCode = 0;

	// Parse application identity once (shared by all producer commands).
	const ASDCore::FApplicationDesc AppDesc = ParseAppIdentity(CmdLine);

	if (!FCString::Stricmp(Command, TEXT("generatesodb")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GenerateSODBs);
		RetCode = ASDTool::GenerateSODBs(AppDesc);
	}
	else if (!FCString::Stricmp(Command, TEXT("setupcompilejobs")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SetupCompileJobs);
		RetCode = ASDTool::SetupCompileJobs(AppDesc);
	}
	else if (!FCString::Stricmp(Command, TEXT("compilepsdbs")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CompilePSDBs);
		RetCode = ASDTool::CompilePSDBs(AppDesc);
	}
	else if (!FCString::Stricmp(Command, TEXT("compileworker")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CompileWorker);
		RetCode = ASDTool::CompileWorker();
	}
	else if (!FCString::Stricmp(Command, TEXT("compilepso")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CompilePSO);
		RetCode = ASDTool::CompilePSO(AppDesc);
	}
	else if (!FCString::Stricmp(Command, TEXT("registerpsdbs")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RegisterPSDBs);
		RetCode = ASDTool::RegisterPSDBs(AppDesc);
	}
	else if (!FCString::Stricmp(Command, TEXT("downloadpsdb")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DownloadPSDBs);
		RetCode = ASDTool::DownloadPSDBs();
	}
	else if (!FCString::Stricmp(Command, TEXT("downloadmanifest")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DownloadManifest);
		RetCode = ASDTool::DownloadManifest();
	}
	else if (!FCString::Stricmp(Command, TEXT("uploadpsdbs")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UploadPSDBs);
		RetCode = ASDTool::UploadPSDBs();
	}
	else if (!FCString::Stricmp(Command, TEXT("version")))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WriteVersion);
		RetCode = WriteVersion();
	}
	else
	{
		UE_LOGF(LogASDTool, Error, "Unknown command: %ls", Command);
		RetCode = 1;
	}

	return RetCode;
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::MainLoop;

	UE::ProjectUtilities::ParseProjectDirFromCommandline(ArgC, ArgV);
	// ASD commands remain the first positional argument. Apply the Program project
	// directory mechanism to the existing -Project option before config initialization.
	for (int32 Index = 1; Index < ArgC; ++Index)
	{
		FString Argument(ArgV[Index]);
		if (Argument.RemoveFromStart(TEXT("-Project="), ESearchCase::IgnoreCase))
		{
			Argument.TrimQuotesInline();
			// Match UE's executable-relative project paths, including a bare filename.
			Argument = FPaths::ConvertRelativePathToFull(Argument);
			// Keep the absolute directory: the executable directory becomes empty when made relative.
			FPlatformMisc::SetOverrideProjectDir(FPaths::GetPath(Argument) + TEXT("/"));
			break;
		}
	}

	FContext Context(ArgC, ArgV);
	FLoop Loop(Context);
	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().ProcessCommandLine(FCommandLine::Get()));
		RequestEngineExit(TEXT("Exiting"));
		// There is no UEngine to broadcast this. The UBA controller stops its job dispatcher on it, which still sends
		// HTTP requests to Horde and must finish before the exit steps unload the HTTP module.
		FCoreDelegates::OnEnginePreExit.Broadcast();
	};
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}
	double StartTime = FPlatformTime::Seconds();

	int32 RetCode = ASDMain();

	// Suppress per-worker timing lines; dispatchers read structured compile reports.
	TArray<FString> Tokens;
	TArray<FString> Switches;
	FCommandLine::Parse(FCommandLine::Get(), Tokens, Switches);
	const bool bSilentChild = (Tokens.Num() >= 1) && IsSilentChildCommand(*Tokens[0]);
	if (!bSilentChild)
	{
		UE_LOGF(LogASDTool, Display, "Total time: %.1f seconds", FPlatformTime::Seconds() - StartTime);
	}

	return RetCode;
}
