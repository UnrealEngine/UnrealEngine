// Copyright Epic Games, Inc. All Rights Reserved.

// `registerpsdbs` command. Thin CLI wrapper around ASDCore::FShaderCacheRegistration: owns the
// arg parsing + on-disk PSDB layout walker (`<dir>/<family>/abi_<ver>/*.psdb[.oodle]` produced by
// the compile worker). The COM / D3D shader-cache work lives in ASDCore.

#include "ASDToolCommands.h"
#include "ASDToolUtil.h"

#include "ASDCompression.h"
#include "ASDPSDBRegistration.h"
#include "ASDUtils.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

namespace ASDTool
{

// ------------------------------------------------------------------
// Command-line arguments
// ------------------------------------------------------------------

struct FRegisterPSDBsArgs
{
	FString PSDBDir;
	FString SODBPath;
	FString OutputDir;
	FString AppName;
	FString ExeFilename;
	FString ExePath;
	FString EngineName;
	FString ComponentName;
	FString AdapterFamilyOverride;
	bool bListOnly     = false;
	bool bUnregister   = false;
	bool bClearAll     = false;
	bool bQueryTargets = false;
};

static void PrintRegisterPSDBsUsage()
{
	UE_LOGF(LogASDTool, Display, "RegisterPSDBs: register Precompiled Shader Databases with the D3D12 runtime");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required flags (for registration):");
	UE_LOGF(LogASDTool, Display, "    -PSDBDir=<dir>            Directory with .psdb or .psdb.oodle files");
	UE_LOGF(LogASDTool, Display, "    -SODBPath=<file>          Path to the SODB file");
	UE_LOGF(LogASDTool, Display, "    -Name=<string>            Application name");
	UE_LOGF(LogASDTool, Display, "    -ExeFilename=<string>     Application exe filename");
	UE_LOGF(LogASDTool, Display, "    -ExePath=<path>           Full path to application exe");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Optional flags:");
	UE_LOGF(LogASDTool, Display, "    -ComponentName=<string>   Component name (default: \"default\")");
	UE_LOGF(LogASDTool, Display, "    -OutputDir=<dir>          Where to write decompressed PSDBs (default: next to .oodle files)");
	UE_LOGF(LogASDTool, Display, "    -AdapterFamily=<string>   Register only for this adapter family (default: auto-detect local GPU)");
	UE_LOGF(LogASDTool, Display, "    -Engine=<string>          Engine name override (default: derived from current engine version, e.g. UnrealEngine5.9)");
	UE_LOGF(LogASDTool, Display, "    -ListOnly                 List existing registrations");
	UE_LOGF(LogASDTool, Display, "    -Unregister               Remove registration for this app");
	UE_LOGF(LogASDTool, Display, "    -ClearAll                 Clear ALL registrations (WARNING)");
	UE_LOGF(LogASDTool, Display, "    -QueryTargets             Query available precompile targets");
	UE_LOGF(LogASDTool, Display, "    -Help                     Print this help message");
}

// Always returns true -- required-field validation is deferred to ValidateRegistrationArgs()
// so that utility commands (list, clear, unregister, query) can run without providing
// registration-only args like -PSDBDir or -SODBPath.
static bool ParseRegisterPSDBsArgs(FRegisterPSDBsArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	OutArgs.bListOnly     = FParse::Param(CmdLine, TEXT("ListOnly"));
	OutArgs.bUnregister   = FParse::Param(CmdLine, TEXT("Unregister"));
	OutArgs.bClearAll     = FParse::Param(CmdLine, TEXT("ClearAll"));
	OutArgs.bQueryTargets = FParse::Param(CmdLine, TEXT("QueryTargets"));

	FParse::Value(CmdLine, TEXT("-PSDBDir="),       OutArgs.PSDBDir);
	FParse::Value(CmdLine, TEXT("-SODBPath="),      OutArgs.SODBPath);
	FParse::Value(CmdLine, TEXT("-OutputDir="),     OutArgs.OutputDir);
	FParse::Value(CmdLine, TEXT("-Name="),          OutArgs.AppName);
	FParse::Value(CmdLine, TEXT("-ExeFilename="),   OutArgs.ExeFilename);
	FParse::Value(CmdLine, TEXT("-ExePath="),       OutArgs.ExePath);
	FParse::Value(CmdLine, TEXT("-Engine="),        OutArgs.EngineName);
	if (OutArgs.EngineName.IsEmpty())
	{
		OutArgs.EngineName = ASDCore::GetDefaultEngineName();
		UE_LOGF(LogASDTool, Display, "-Engine not specified, defaulting to '%ls' (derived from current engine version)", *OutArgs.EngineName);
	}
	FParse::Value(CmdLine, TEXT("-ComponentName="), OutArgs.ComponentName);
	FParse::Value(CmdLine, TEXT("-AdapterFamily="), OutArgs.AdapterFamilyOverride);

	if (OutArgs.ComponentName.IsEmpty())
	{
		OutArgs.ComponentName = TEXT("default");
	}

	return true;
}

static bool ValidateRegistrationArgs(const FRegisterPSDBsArgs& Args)
{
	if (Args.PSDBDir.IsEmpty() || Args.SODBPath.IsEmpty() || Args.AppName.IsEmpty() ||
		Args.ExeFilename.IsEmpty() || Args.ExePath.IsEmpty())
	{
		PrintRegisterPSDBsUsage();
		if (Args.PSDBDir.IsEmpty())     UE_LOGF(LogASDTool, Error, "Missing -PSDBDir");
		if (Args.SODBPath.IsEmpty())    UE_LOGF(LogASDTool, Error, "Missing -SODBPath");
		if (Args.AppName.IsEmpty())     UE_LOGF(LogASDTool, Error, "Missing -Name");
		if (Args.ExeFilename.IsEmpty()) UE_LOGF(LogASDTool, Error, "Missing -ExeFilename");
		if (Args.ExePath.IsEmpty())     UE_LOGF(LogASDTool, Error, "Missing -ExePath");
		return false;
	}
	return true;
}

/** Construct an ASDCore::FApplicationDesc from the parsed CLI args. AppVersion / EngineVersion
 *  come from ASDCore helpers so the registerpsdbs CLI and the D3D12RHI auto-register path
 *  produce the same identity tuple. */
static ASDCore::FApplicationDesc MakeApplicationDesc(const FRegisterPSDBsArgs& Args)
{
	ASDCore::FApplicationDesc Desc;
	Desc.AppName       = Args.AppName;
	Desc.ExeFilename   = Args.ExeFilename;
	Desc.ExePath       = Args.ExePath;
	Desc.EngineName    = Args.EngineName;
	Desc.AppVersion    = ASDCore::GetDefaultAppVersion();
	Desc.EngineVersion = ASDCore::GetDefaultEngineVersion();
	return Desc;
}

/** Walk the PSDB directory for files matching the target adapter family. The layout produced
 *  by the compile worker is `<PSDBDir>/<SafeFamilyName>/abi_<ver>/*.psdb[.oodle]`; we fall back
 *  to a full-tree walk if the family-specific subdir doesn't exist. */
static int32 FindPSDBFiles(const FRegisterPSDBsArgs& Args,
                           const FString& AdapterFamily,
                           TArray<FString>& OutPSDBFiles)
{
	if (Args.PSDBDir.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "PSDBDir is empty -- cannot search for PSDB files");
		return 1;
	}

	// Sanitized family name for folder lookup (: replaced with _)
	FString SafeFamilyName = AdapterFamily;
	SafeFamilyName.ReplaceCharInline(TCHAR(':'), TCHAR('_'));

	FString FamilyDir = Args.PSDBDir / SafeFamilyName;

	const FString SearchRoot = FPaths::DirectoryExists(FamilyDir) ? FamilyDir : Args.PSDBDir;

	IFileManager::Get().FindFilesRecursive(OutPSDBFiles, *SearchRoot, TEXT("*.psdb"), true, false);

	// Append .psdb.oodle entries, but skip any whose decompressed sibling is already present --
	// an uncompressed .psdb takes precedence over its .oodle source. Without this dedup, both
	// would map to the same FinalPSDBPath in PrepareRegistrationEntries and produce duplicate
	// registration entries (and silently re-decompress over the existing .psdb).
	TArray<FString> OodleFiles;
	IFileManager::Get().FindFilesRecursive(OodleFiles, *SearchRoot, TEXT("*.psdb.oodle"), true, false);

	// Case-insensitive sibling lookup (Windows FS is case-insensitive; tools may produce mixed case).
	TSet<FString> ExistingPSDBsLower;
	ExistingPSDBsLower.Reserve(OutPSDBFiles.Num());
	for (const FString& PSDB : OutPSDBFiles)
	{
		ExistingPSDBsLower.Add(PSDB.ToLower());
	}
	for (const FString& OodleFile : OodleFiles)
	{
		// "foo.psdb.oodle" -> sibling uncompressed path is "<dir>/foo.psdb"
		const FString SiblingPSDB = FPaths::GetPath(OodleFile) / FPaths::GetBaseFilename(OodleFile);
		if (!ExistingPSDBsLower.Contains(SiblingPSDB.ToLower()))
		{
			OutPSDBFiles.Add(OodleFile);
		}
	}

	if (OutPSDBFiles.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No PSDB files found for adapter family '%ls' in '%ls'", *AdapterFamily, *Args.PSDBDir);
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "Found %d PSDB file(s) for %ls", OutPSDBFiles.Num(), *AdapterFamily);

	return 0;
}

/** Decompress .oodle files and build ASDCore::FPSDBEntry list for RegisterComponent.
 *
 *  NOTE: When -OutputDir is specified, all PSDBs decompress into a flat directory using only
 *  the base filename. PSDBs with the same name from different adapter-family subdirectories
 *  (e.g. AMD/default.psdb and NVIDIA/default.psdb) will collide. -OutputDir is intended for
 *  single-family use; for multi-family flows omit it and let each PSDB decompress alongside
 *  its source file. */
static int32 PrepareRegistrationEntries(const FRegisterPSDBsArgs& Args,
                                        const FString& AdapterFamily,
                                        const TArray<FString>& PSDBFiles,
                                        TArray<ASDCore::FPSDBEntry>& OutEntries)
{
	for (const FString& PSDBFile : PSDBFiles)
	{
		FString FinalPSDBPath = PSDBFile;

		if (PSDBFile.EndsWith(TEXT(".oodle")))
		{
			FString DecompressedName = FPaths::GetBaseFilename(PSDBFile); // strips .oodle, leaves .psdb
			FString DecompressedDir  = Args.OutputDir.IsEmpty() ? FPaths::GetPath(PSDBFile) : Args.OutputDir;
			FinalPSDBPath            = DecompressedDir / DecompressedName;

			// Guard against silent overwrites when multiple source subdirectories (e.g. AMD/, NVIDIA/)
			// contain PSDBs with identical names being flattened into a shared -OutputDir.
			if (!Args.OutputDir.IsEmpty() && IFileManager::Get().FileExists(*FinalPSDBPath))
			{
				UE_LOGF(LogASDTool, Error, "Output collision: %ls already exists. -OutputDir is for single-family use; omit it for multi-family flows.", *FinalPSDBPath);
				return 1;
			}

			if (!ASDCore::DecompressFile(PSDBFile, FinalPSDBPath, ASDCore::PSDBCompressedMagic))
			{
				UE_LOGF(LogASDTool, Error, "Failed to decompress: %ls", *PSDBFile);
				return 1;
			}
		}

		ASDCore::FPSDBEntry Entry;
		Entry.AdapterFamily = AdapterFamily;
		Entry.PSDBPath      = FPaths::ConvertRelativePathToFull(FinalPSDBPath);
		OutEntries.Add(MoveTemp(Entry));
	}

	return 0;
}

/** Handle utility-only commands (list, clear, unregister, query). Returns -1 if not a utility
 *  command (caller should proceed with the full register flow). */
static int32 HandleUtilityCommand(const FRegisterPSDBsArgs& Args,
                                  ASDCore::FShaderCacheRegistration& Registration)
{
	if (Args.bClearAll)
	{
		return Registration.ClearAll() ? 0 : 1;
	}

	if (Args.bListOnly)
	{
		return Registration.ListRegistrations() ? 0 : 1;
	}

	if (Args.bUnregister)
	{
		if (Args.ExePath.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "Missing -ExePath for unregister");
			return 1;
		}
		return Registration.Unregister(Args.ExePath) ? 0 : 1;
	}

	if (Args.bQueryTargets)
	{
		if (Args.ExeFilename.IsEmpty() || Args.AppName.IsEmpty() || Args.EngineName.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "Missing -Name, -ExeFilename, or -Engine for query");
			return 1;
		}
		return Registration.QueryPrecompileTargets(MakeApplicationDesc(Args)) ? 0 : 1;
	}

	return -1; // Not a utility command
}

// ------------------------------------------------------------------
// Main
// ------------------------------------------------------------------

int32 RegisterPSDBs()
{
	const TCHAR* CmdLine = FCommandLine::Get();

	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintRegisterPSDBsUsage();
		return 0;
	}

	FRegisterPSDBsArgs Args;
	if (!ParseRegisterPSDBsArgs(Args))
	{
		return 1;
	}

	// ---- Initialize ----

	ASDCore::FShaderCacheRegistration Registration;
	if (!Registration.Initialize(TEXT("ASDTool")))
	{
		return 1;
	}

	// ---- Handle utility commands ----

	int32 UtilityResult = HandleUtilityCommand(Args, Registration);
	if (UtilityResult >= 0)
	{
		return UtilityResult;
	}

	// ---- Validate registration args ----

	if (!ValidateRegistrationArgs(Args))
	{
		return 1;
	}

	const ASDCore::FApplicationDesc AppDesc = MakeApplicationDesc(Args);

	// ---- Determine adapter family ----

	FString AdapterFamily = Args.AdapterFamilyOverride;
	if (AdapterFamily.IsEmpty())
	{
		UE_LOGF(LogASDTool, Display, "Auto-detecting local adapter family...");
		ASDCore::FLocalAdapterInfo LocalInfo;
		if (!Registration.GetLocalAdapterFamily(AppDesc, LocalInfo))
		{
			UE_LOGF(LogASDTool, Error, "Failed to detect local adapter family. Use -AdapterFamily= to specify manually.");
			return 1;
		}
		AdapterFamily = LocalInfo.AdapterFamily;
	}
	UE_LOGF(LogASDTool, Display, "Target adapter family: %ls", *AdapterFamily);

	// ---- Find PSDB files for this adapter family ----

	TArray<FString> PSDBFiles;
	int32 Result = FindPSDBFiles(Args, AdapterFamily, PSDBFiles);
	if (Result != 0)
	{
		return Result;
	}

	// ---- Decompress .oodle files if needed ----

	TArray<ASDCore::FPSDBEntry> RegisterEntries;
	Result = PrepareRegistrationEntries(Args, AdapterFamily, PSDBFiles, RegisterEntries);
	if (Result != 0)
	{
		return Result;
	}

	// ---- Register application ----

	if (!Registration.RegisterApplication(AppDesc))
	{
		return 1;
	}

	// ---- Register component with PSDB entries ----

	FString FullSODBPath = FPaths::ConvertRelativePathToFull(Args.SODBPath);
	if (!Registration.RegisterComponent(Args.ComponentName, FullSODBPath, RegisterEntries))
	{
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Registration completed successfully.");

	return 0;
}

} // namespace ASDTool
