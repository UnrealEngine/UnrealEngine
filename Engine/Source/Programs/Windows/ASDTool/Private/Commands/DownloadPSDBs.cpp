// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commands/ASDToolCommands.h"
#include "Utils/ASDToolUtil.h"

#include "ASDCompression.h"
#include "ASDPSDBRegistration.h"
#include "ASDUtils.h"
#include "ASDFiles/PSDBFile.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"

namespace ASDTool
{

// ================================================================================================
// downloadpsdb -- detect local GPU, download matching PSDB from a staged build, decompress in
// place, and stage it in the runtime's auto-registration directory.
//
// Registration is left to the runtime (knows its own ExePath) or the launcher (EGS).
//
// Usage: ASDTool downloadpsdb -Host=<url> -Namespace=<ns> -Bucket=<bucket> -BuildId=<id>
//          -OutputDir=<staged-build-base>
//          [-BuildPartName=<name>]      default: "PSDBCollection"
// ================================================================================================

//--------------------------------------------------------------------------------------------------
// Command-line arguments
//--------------------------------------------------------------------------------------------------

struct FDownloadPSDBsArgs
{
	FString Host;
	FString Namespace;
	FString Bucket;
	FString BuildId;
	FString BuildPartName;
	FString ZenExe;
	FString OutputDir;
};

static void PrintUsage()
{
	UE_LOGF(LogASDTool, Display, "downloadpsdb: detect local GPU adapter and download the matching PSDB from a staged build");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required:");
	UE_LOGF(LogASDTool, Display, "    -Host=<url>               Cloud Builds host");
	UE_LOGF(LogASDTool, Display, "    -Namespace=<ns>           Zen builds namespace");
	UE_LOGF(LogASDTool, Display, "    -Bucket=<bucket>          Zen builds bucket");
	UE_LOGF(LogASDTool, Display, "    -BuildId=<id>             Zen build id");
	UE_LOGF(LogASDTool, Display, "    -OutputDir=<dir>          Staged-build base; PSDBs land at <OutputDir>/%ls/<source-filename>", *ASDCore::GetDefaultPSDBInstallSubdir());
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Optional:");
	UE_LOGF(LogASDTool, Display, "    -BuildPartName=<name>     Zen build part name (default: \"PSDBCollection\")");
	UE_LOGF(LogASDTool, Display, "    -ZenExe=<path>            zen.exe to invoke (default: UE_ZEN_BINARY_PATH or engine default)");

}

static bool ParseArgs(FDownloadPSDBsArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FParse::Value(CmdLine, TEXT("-Host="),             OutArgs.Host);
	FParse::Value(CmdLine, TEXT("-Namespace="),        OutArgs.Namespace);
	FParse::Value(CmdLine, TEXT("-Bucket="),           OutArgs.Bucket);
	FParse::Value(CmdLine, TEXT("-BuildId="),          OutArgs.BuildId);
	FParse::Value(CmdLine, TEXT("-BuildPartName="),    OutArgs.BuildPartName);
	FParse::Value(CmdLine, TEXT("-ZenExe="),           OutArgs.ZenExe);
	FParse::Value(CmdLine, TEXT("-OutputDir="),        OutArgs.OutputDir);

	if (OutArgs.BuildPartName.IsEmpty())
	{
		OutArgs.BuildPartName = TEXT("PSDBCollection");
	}

	auto MissingArg = [&](const TCHAR* Name) -> bool
	{
		PrintUsage();
		UE_LOGF(LogASDTool, Error, "downloadpsdb: %ls is required", Name);
		return false;
	};

	if (OutArgs.Host.IsEmpty())      { return MissingArg(TEXT("-Host"));      }
	if (OutArgs.Namespace.IsEmpty()) { return MissingArg(TEXT("-Namespace")); }
	if (OutArgs.Bucket.IsEmpty())    { return MissingArg(TEXT("-Bucket"));    }
	if (OutArgs.BuildId.IsEmpty())   { return MissingArg(TEXT("-BuildId"));   }
	if (OutArgs.OutputDir.IsEmpty()) { return MissingArg(TEXT("-OutputDir")); }

	return true;
}

//--------------------------------------------------------------------------------------------------
// Adapter detection: reuses the D3D shader-cache COM API -- no IHV plugin DLLs needed.
//--------------------------------------------------------------------------------------------------

static bool DetectLocalAdapter(FString& OutAdapterFamily, uint64& OutABIVersion)
{
	ASDCore::FShaderCacheRegistration Registration;
	if (!Registration.Initialize(TEXT("ASDTool")))
	{
		return false;
	}

	// GetLocalAdapter only needs the engine identity to report the local GPU.
	ASDCore::FApplicationDesc AppDesc;
	AppDesc.EngineName    = ASDCore::GetDefaultEngineName();
	AppDesc.AppVersion    = ASDCore::GetDefaultAppVersion();
	AppDesc.EngineVersion = ASDCore::GetDefaultEngineVersion();

	ASDCore::FLocalAdapterInfo LocalInfo;
	if (!Registration.GetLocalAdapter(AppDesc, LocalInfo))
	{
		UE_LOGF(LogASDTool, Error, "downloadpsdb: failed to detect local adapter family via D3D12 shader-cache COM API");
		return false;
	}

	if (LocalInfo.AdapterFamily.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "downloadpsdb: local adapter family is empty -- no D3D12-capable GPU?");
		return false;
	}

	OutAdapterFamily = LocalInfo.AdapterFamily;
	// Download only the highest ABI supported by this local adapter. Compile jobs may contain
	// all supported ABIs, but the runtime download needs one matching local installation.
	OutABIVersion = LocalInfo.MaxABIVersion;

	UE_LOGF(LogASDTool, Display, "downloadpsdb: detected adapter family '%ls', max ABI %llu",
		*OutAdapterFamily, OutABIVersion);

	return true;
}

// Path-scoped wildcard for the local family+ABI subfolder. Future-proofs against multiple PSDBs
// per (family, ABI); narrower than bare "*.psdb" which would pull all families and collide on
// shared basenames after flattening.
static FString BuildPSDBWildcard(const FString& AdapterFamily, uint64 ABIVersion)
{
	const FString SafeFamilyName = ASDCore::SanitizeAdapterFamilyName(AdapterFamily);
	return FString::Printf(TEXT("PSDB/%s/abi_%llu/*.psdb"), *SafeFamilyName, ABIVersion);
}

//--------------------------------------------------------------------------------------------------
// Zen download invocation. Caller flattens the resulting nested layout.
//--------------------------------------------------------------------------------------------------

static bool DownloadViaZen(const FDownloadPSDBsArgs& Args,
                           const FString& ZenLocalPath,
                           const FString& Wildcard)
{
	// Explicit CLI path wins, followed by UE_ZEN_BINARY_PATH, then the engine default.
	FString ZenUtilityPath = Args.ZenExe;
	if (ZenUtilityPath.IsEmpty())
	{
		ZenUtilityPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_ZEN_BINARY_PATH"));
	}
	if (ZenUtilityPath.IsEmpty())
	{
		ZenUtilityPath = FPaths::ConvertRelativePathToFull(
			FPaths::EngineDir() / TEXT("Binaries/Win64/zen.exe"));
	}
	else
	{
		UE_LOGF(LogASDTool, Display, "downloadpsdb: using zen path '%ls'", *ZenUtilityPath);
	}
	if (!FPaths::FileExists(ZenUtilityPath))
	{
		UE_LOGF(LogASDTool, Error,
			"downloadpsdb: could not locate zen.exe at '%ls'. Set -ZenExe= or UE_ZEN_BINARY_PATH to override.",
			*ZenUtilityPath);
		return false;
	}

	// OidcToken.exe at its default engine path. If not found, zen will use its own cached
	// refresh token (which may expire, producing a 401).
	const FString OidcTokenPath = FPaths::ConvertRelativePathToFull(
		FPaths::EngineDir() / TEXT("Binaries/DotNET/OidcToken/win-x64/OidcToken.exe"));
	const bool bHaveOidcToken = FPaths::FileExists(OidcTokenPath);
	if (!bHaveOidcToken)
	{
		UE_LOGF(LogASDTool, Warning,
			"downloadpsdb: OidcToken.exe not found at '%ls' -- zen will rely on its cached "
			"refresh token. If that token has expired the download will fail with HTTP 401. "
			"Refresh the token via UGS or OidcToken.exe.",
			*OidcTokenPath);
	}

	// Escape according to CommandLineToArgvW rules. Backslashes immediately before a quote
	// or the end of the argument must be doubled, otherwise a trailing path separator escapes
	// the closing quote.
	auto EscapeArg = [](const FString& Arg)
	{
		FString Escaped;
		int32 NumBackslashes = 0;
		for (TCHAR C : Arg)
		{
			if (C == TEXT('\\'))
			{
				++NumBackslashes;
				continue;
			}

			const int32 NumOutputBackslashes = NumBackslashes * 2 + (C == TEXT('\"') ? 1 : 0);
			for (int32 Index = 0; Index < NumOutputBackslashes; ++Index)
			{
				Escaped.AppendChar(TEXT('\\'));
			}
			Escaped.AppendChar(C);
			NumBackslashes = 0;
		}

		for (int32 Index = 0; Index < NumBackslashes * 2; ++Index)
		{
			Escaped.AppendChar(TEXT('\\'));
		}
		return Escaped;
	};

	// Mirrors BuildServerInterface.cpp StartBuildTransfer. All values are both quoted AND
	// escaped for robustness against spaces and special characters.
	FString ZenArgs = FString::Printf(
		TEXT("builds download --log-progress --host \"%s\" --namespace \"%s\" --bucket \"%s\" --build-id \"%s\" --build-part-name \"%s\" --local-path \"%s\" --wildcard \"%s\""),
		*EscapeArg(Args.Host),
		*EscapeArg(Args.Namespace),
		*EscapeArg(Args.Bucket),
		*EscapeArg(Args.BuildId),
		*EscapeArg(Args.BuildPartName),
		*EscapeArg(FPaths::ConvertRelativePathToFull(ZenLocalPath)),
		*EscapeArg(Wildcard));

	if (bHaveOidcToken)
	{
		ZenArgs += FString::Printf(TEXT(" --oidctoken-exe-path \"%s\""), *EscapeArg(OidcTokenPath));
	}

	UE_LOGF(LogASDTool, Display, "downloadpsdb: invoking zen: %ls %ls", *ZenUtilityPath, *ZenArgs);

	FString ZenOutput;
	const int32 ExitCode = RunProcess(ZenUtilityPath, ZenArgs, ZenOutput, /*bLogOutput=*/true);
	if (ExitCode != 0)
	{
		UE_LOGF(LogASDTool, Error, "downloadpsdb: zen exited with code %d", ExitCode);
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------------------
// Log the downloaded PSDB's identity row. Non-fatal: missing app_id is a warning, not an error.
//--------------------------------------------------------------------------------------------------

static void LogPSDBIdentity(const FString& PSDBPath)
{
	FPSDBMetadata Meta;
	if (!ReadPSDBMetadata(PSDBPath, Meta))
	{
		UE_LOGF(LogASDTool, Warning, "downloadpsdb: could not read identity from '%ls'", *PSDBPath);
		return;
	}

	UE_LOGF(LogASDTool, Display,
		"downloadpsdb: PSDB identity -- AppName='%ls' ExeFilename='%ls' EngineName='%ls' "
		"AppVersion=%llu EngineVersion=%llu Family='%ls' ABI=%llu",
		*Meta.AppName, *Meta.ExeFilename, *Meta.EngineName,
		Meta.AppVersion, Meta.EngineVersion,
		*Meta.Family, Meta.Abi);
}

//--------------------------------------------------------------------------------------------------
// Flatten the nested zen layout into InstallDir: move each *.psdb up preserving source filename,
// decompress in place (runtime expects uncompressed), log identity. Assumes one (family, ABI)
// per call; cross-family invocations would collide on shared basenames.
//--------------------------------------------------------------------------------------------------

static int32 InstallPSDBsFromNestedLayout(const FString& InstallDir,
                                          const FString& AdapterFamily,
                                          uint64 ABIVersion,
                                          const FString& BuildPartName)
{
	const FString SafeFamilyName = ASDCore::SanitizeAdapterFamilyName(AdapterFamily);
	const FString DownloadedNestedDir = InstallDir
		/ TEXT("PSDB") / SafeFamilyName / FString::Printf(TEXT("abi_%llu"), ABIVersion);

	TArray<FString> FoundPSDBs;
	IFileManager::Get().FindFiles(FoundPSDBs, *(DownloadedNestedDir / TEXT("*.psdb")), true, false);

	if (FoundPSDBs.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error,
			"downloadpsdb: no PSDB files found in '%ls' after download. "
			"Check that the build contains a %ls part for adapter '%ls' ABI %llu.",
			*DownloadedNestedDir, *BuildPartName, *AdapterFamily, ABIVersion);
		return 1;
	}

	for (const FString& PSDBName : FoundPSDBs)
	{
		const FString DownloadedPath = DownloadedNestedDir / PSDBName;
		const FString FinalPath      = InstallDir / PSDBName;

		if (!ASDCore::DecompressFileInPlace(DownloadedPath, ASDCore::PSDBCompressedMagic))
		{
			UE_LOGF(LogASDTool, Error, "downloadpsdb: failed to decompress PSDB '%ls'", *DownloadedPath);
			IFileManager::Get().Delete(*DownloadedPath, /*RequireExists=*/false, /*EvenReadOnly=*/true);
			return 1;
		}

		if (!IFileManager::Get().Move(*FinalPath, *DownloadedPath, /*bReplace=*/true, /*bEvenIfReadOnly=*/true))
		{
			UE_LOGF(LogASDTool, Error, "downloadpsdb: failed to move decompressed PSDB '%ls' -> '%ls'", *DownloadedPath, *FinalPath);
			return 1;
		}

		LogPSDBIdentity(FinalPath);

		UE_LOGF(LogASDTool, Display, "downloadpsdb: PSDB installed at '%ls'", *FinalPath);
	}

	// Best-effort cleanup of the now-empty nested scaffolding. Failure here is benign.
	IFileManager::Get().DeleteDirectory(*DownloadedNestedDir,            /*RequireExists=*/false, /*Tree=*/false);
	IFileManager::Get().DeleteDirectory(*(InstallDir / TEXT("PSDB") / SafeFamilyName), false, false);
	IFileManager::Get().DeleteDirectory(*(InstallDir / TEXT("PSDB")),                  false, false);

	UE_LOGF(LogASDTool, Display,
		"downloadpsdb: %d PSDB(s) staged at '%ls'. Runtime auto-registration (via the ASD "
		"shader-cache CVAR) will pick them up at startup.",
		FoundPSDBs.Num(), *InstallDir);

	return 0;
}

//--------------------------------------------------------------------------------------------------
// Main entry point
//--------------------------------------------------------------------------------------------------

int32 DownloadPSDBs()
{
	const TCHAR* CmdLine = FCommandLine::Get();

	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintUsage();
		return 0;
	}

	FDownloadPSDBsArgs Args;
	if (!ParseArgs(Args))
	{
		return 1;
	}

	// ---- Resolve install directory ----
	//
	// Matches what ASDCore::GetDefaultPSDBDirectory() returns when run from the staged build.
	const FString InstallDir = FPaths::ConvertRelativePathToFull(Args.OutputDir / ASDCore::GetDefaultPSDBInstallSubdir());
	if (!IFileManager::Get().MakeDirectory(*InstallDir, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "downloadpsdb: failed to create install directory '%ls'", *InstallDir);
		return 1;
	}
	UE_LOGF(LogASDTool, Display, "downloadpsdb: install dir: %ls", *InstallDir);

	// ---- Detect local adapter via D3D12 shader-cache COM (no IHV plugin needed) ----

	FString AdapterFamily;
	uint64  ABIVersion = 0;
	if (!DetectLocalAdapter(AdapterFamily, ABIVersion))
	{
		return 1;
	}

	// ---- Download via zen, then flatten ----
	//
	// Zen preserves in-part paths under --local-path: files land at
	// <InstallDir>/PSDB/<SafeFamilyName>/abi_<ABI>/*.psdb. We flatten them into <InstallDir>.

	const FString Wildcard = BuildPSDBWildcard(AdapterFamily, ABIVersion);
	UE_LOGF(LogASDTool, Verbose, "downloadpsdb: wildcard: %ls", *Wildcard);

	if (!DownloadViaZen(Args, InstallDir, Wildcard))
	{
		return 1;
	}

	return InstallPSDBsFromNestedLayout(InstallDir, AdapterFamily, ABIVersion, Args.BuildPartName);
}

} // namespace ASDTool
