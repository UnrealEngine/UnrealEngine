// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreDependencyViewer.h"
#include "SIoStoreDependencyViewer.h"
#include "IoStoreLoader.h"
#include "ContainerGraph.h"
#include "RequiredProgramMainCPPInclude.h"
#include "StandaloneRenderer.h"
#include "Framework/Application/SlateApplication.h"
#include "FIoStoreScript.h"
#include "FIoStoreScriptRunner.h"
#include "IoStoreZenQuery.h"
#include "IoStoreConfigHelpers.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoStore.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"

DEFINE_LOG_CATEGORY(LogIoStoreDependencyViewer);

IMPLEMENT_APPLICATION(IoStoreDependencyViewer, "IoStoreDependencyViewer");

namespace
{
	// PreInit writes the whole command line to the log (FApp::PrintStartupLogMessages), so -cryptokey arguments
	// are removed from ArgV before PreInit sees them. Accepts any '-' / '/' switch prefix and both
	// "-cryptokey=<value>" and "-cryptokey <value>". Returns the values joined with ',', or unset if there
	// were none.
	TOptional<FString> ExtractInlineCryptoKeyArgs(int32& ArgC, TCHAR* ArgV[])
	{
		constexpr FStringView SwitchName = TEXTVIEW("cryptokey");
		TOptional<FString> InlineKeys;
		int32 KeptArgC = 0;
		// Pointers lifted out of ArgV. They have to go back into the unused tail slots below:
		// on platforms without a TCHAR wmain, INT32_MAIN_INT32_ARGC_TCHAR_ARGV (Platform.h)
		// wraps main(), new[]s every ArgV entry, passes ArgC to tchar_main BY VALUE, and then
		// delete[]s ArgV[0..its own ArgC). Compacting without restoring would leave duplicate
		// pointers in the tail (double free) and never free the removed ones (a leak that also
		// keeps the AES key text resident).
		TArray<TCHAR*, TInlineAllocator<4>> RemovedArgs;
		for (int32 ArgIndex = 0; ArgIndex < ArgC; ++ArgIndex)
		{
			const FStringView Arg(ArgV[ArgIndex]);
			FStringView Name = Arg;
			while (Name.StartsWith(TEXT('-')) || Name.StartsWith(TEXT('/')))
			{
				Name.RightChopInline(1);
			}

			const FStringView AfterName = Name.RightChop(SwitchName.Len());
			const bool bIsInlineKeySwitch = ArgIndex > 0
				&& Name.Len() < Arg.Len()
				&& Name.StartsWith(SwitchName, ESearchCase::IgnoreCase)
				&& (AfterName.IsEmpty() || AfterName.StartsWith(TEXT('=')));
			if (!bIsInlineKeySwitch)
			{
				ArgV[KeptArgC++] = ArgV[ArgIndex];
				continue;
			}

			RemovedArgs.Add(ArgV[ArgIndex]);

			FStringView Value = AfterName.RightChop(1);
			if (AfterName.IsEmpty() && ArgIndex + 1 < ArgC)
			{
				Value = FStringView(ArgV[++ArgIndex]);
				RemovedArgs.Add(ArgV[ArgIndex]);
			}
			if (InlineKeys.IsSet())
			{
				InlineKeys.GetValue() += TEXT(',');
				InlineKeys.GetValue() += Value;
			}
			else
			{
				InlineKeys.Emplace(Value);
			}
		}
		// Park the removed pointers in the now-unused tail so ArgV still owns every original
		// pointer exactly once, whatever ArgC the caller's cleanup loop uses.
		for (int32 RemovedIndex = 0; RemovedIndex < RemovedArgs.Num(); ++RemovedIndex)
		{
			ArgV[KeptArgC + RemovedIndex] = RemovedArgs[RemovedIndex];
		}

		ArgC = KeptArgC;
		return InlineKeys;
	}

	/**
	 * Reads a -Key=value / Key=value switch, matching only at a token boundary.
	 *
	 * Not FParse::Value: it accepts its key after any non-alphanumeric character, so it also
	 * matches the key inside another argument's value and would route an export on the strength of
	 * a path. Quotes are trimmed because the caller compares the value against graph names.
	 *
	 * @return false when the switch is absent or carries no value.
	 */
	bool FindSwitchValue(const TCHAR* Key, FString& OutValue)
	{
		const TCHAR* Stream = FCommandLine::Get();
		FString Token;
		while (FParse::Token(Stream, Token, /*UseEscape=*/false))
		{
			if (!Token.StartsWith(TEXT("-")) && !Token.StartsWith(TEXT("/")))
			{
				continue;
			}

			const FString Flag = Token.RightChop(1);
			if (Flag.StartsWith(Key, ESearchCase::IgnoreCase))
			{
				OutValue = Flag.RightChop(FCString::Strlen(Key));
				OutValue.TrimQuotesInline();
				return !OutValue.IsEmpty();
			}
		}
		return false;
	}
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	const TOptional<FString> InlineCryptoKeys = ExtractInlineCryptoKeyArgs(ArgC, ArgV);

	// Initialize core
	int32 PreInitResult = GEngineLoop.PreInit(ArgC, ArgV);
	if (PreInitResult != 0)
	{
		// PreInit failed - abort before using subsystems that assume successful initialization
		return PreInitResult;
	}

	// A container can only be read by a build that knows its format version, so the most common
	// failure is a stale copy of this tool rather than a bad build. State the supported range up
	// front so a version rejection later in the log can be recognised for what it is.
	UE_LOGF(LogIoStoreDependencyViewer, Display,
		"IoStoreDependencyViewer %ls. Supports TOC versions %d-%d, container header versions %d-%d, on-demand TOC %d.%d.",
		*FEngineVersion::Current().ToString(),
		static_cast<int32>(EIoStoreTocVersion::DirectoryIndex), static_cast<int32>(EIoStoreTocVersion::Latest),
		static_cast<int32>(EIoContainerHeaderVersion::NoExportInfo), static_cast<int32>(EIoContainerHeaderVersion::Latest),
		static_cast<int32>(UE::IoStore::Serialization::EOnDemandTocMajorVersion::Latest),
		static_cast<int32>(UE::IoStore::Serialization::EOnDemandTocMinorVersion::Latest));

	// Track exit code for test modes
	int32 ExitCode = 0;
	bool bRunGuiMode = true;

	FString ContainerAssetsProbe;
	const bool bHasContainerAssetsCommand =
		FindSwitchValue(TEXT("ExportContainerAssets="), ContainerAssetsProbe);

	// Show help if requested
	if (FParse::Param(FCommandLine::Get(), TEXT("help")) || FParse::Param(FCommandLine::Get(), TEXT("h")) || FParse::Param(FCommandLine::Get(), TEXT("?")))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "IoStore Dependency Viewer");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "========================");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "GUI Mode (default):");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe [-Path=<directory>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -Path names a directory to read. -TestCloudDownload uses -DownloadPath when -Path");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    is absent, and -TestTocToCSV takes -DownloadPath only. Every mode that downloads a");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    build REQUIRES one -- there is no default, because every default this used to have");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    wrote to the source drive. The path must be fully qualified: 'D:foo' and '\\foo' are");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    refused along with relative ones, because they resolve against the process's");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    current directory or drive. The path you give is not wiped: the build lands in an");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    IoStoreDependencyViewer subfolder of it, and only that subfolder is cleaned.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Every other mode's path flags are in its own section.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Script Mode:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -Script=<file.json>");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Runs a JSON script to automate GUI operations.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Actions: LoadCloudBuild, LoadCloudBuildIni, LoadDirectory,");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "             ListBuilds, Wait, ExportAssets, ExportDeps, SelectAsset, Quit");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - List Buckets:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ListBuckets -namespace=<ns> [-output=<file>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Lists all buckets in a namespace. Use to find bucket names for -ListBuilds.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - List Builds:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ListBuilds -namespace=<ns> [-bucket=<name>] [-filter=<pattern>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "      [-max=<N>] [-since=<YYYY-MM-DD>] [-before=<YYYY-MM-DD>] [-minCL=<N>] [-maxCL=<N>] [-output=<file>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Queries available cloud builds and outputs JSON.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -bucket=<name>     Query only this bucket (skips namespace enumeration, much faster)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -max=<N>           Per-bucket cap. Default 0 = zen server default (~500).");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "                       Raise this to find builds older than the 500 most recent.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -since=<date>      Keep builds with createdAt >= date (ISO-8601, e.g. 2026-03-01)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -before=<date>     Keep builds with createdAt < date (ISO-8601)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -minCL=<N>         Keep builds with changelist >= N");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -maxCL=<N>         Keep builds with changelist <= N");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - Export Assets:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ExportAssets -output=<file> <source>");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Exports all assets and metadata to JSON.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - Export Dependencies:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ExportDeps -output=<file> <source> [-root=<package>] [-depth=<n>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Exports dependency graph to JSON. Without -root, exports full flat table.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    With -root, exports BFS subgraph from that package to -depth.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Per-asset entries also carry hard_missing / soft_missing arrays listing");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    deps that point outside the loaded build (cook-completeness).");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ExportContainerGraph -output=<file> <source>");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Pak-to-pak dependencies: containers, edges with hard/soft counts and sample");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    justifying assets, and any dependency cycles.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ExportEdgeAssets -from=<container> -to=<container> -output=<file> <source>");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Every asset reference behind one pak-to-pak edge (the full list, not a sample).");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Partial loads (-ExportAssets, -ExportDeps and -Script):");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  The export modes exit 1 if a container failed to load, because the export still");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  writes and an asset count cannot tell a whole build from part of one. -Script");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  exits 1 if any export step it ran was over a load with failed containers, and says");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  nothing about a load it never exported. Detection is at");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  container granularity: a container that loads but drops individual chunks is");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  logged, not counted.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -AllowPartialLoad      Exit 0 anyway. Every export carries a containerLoad object");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "                         (complete, containersAttempted/Loaded/Failed, failureReasons)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "                         so a consumer can still tell which it got.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - Download Build (no export):");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -DownloadBuild -namespace=<ns> -bucket=<name> -BuildId=<id> [-DownloadPath=<dir>] [-partial]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -partial downloads metadata only (TOCs + .umeta, no .ucas): enough for dependency");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    and container graphs, and a tiny fraction of the size.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Downloads a cloud build to disk and exits. -DownloadPath overrides the");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    download location. REQUIRED -- there is no default.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Source options (for -ExportAssets and -ExportDeps):");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -ini=<download.ini>    Load from a previously downloaded cloud build");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -path=<directory>      Load from a local directory with .utoc files");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -namespace=<ns> -bucket=<bucket> -BuildId=<id>  Download from cloud then export");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -DownloadPath=<dir>    Where to download. REQUIRED when the source is a cloud build.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    [-partial]             Use partial/metadata-only download");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -cryptokeys=<file>[+<file>...]    AES keys from keychain crypto.json file(s)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -cryptokey=<GUID>:<base64 key>[,<GUID>:<base64 key>...]  Inline AES key(s)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Both also apply to GUI and -Script loads, and win over crypto.json keys found in the load");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    directory that have the same GUID.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");

		// Skip GUI mode and let the function fall through to the shared shutdown sequence
		// at the bottom — that path handles RequestEngineExit/OnExit/UnloadModules/AppPreExit/AppExit
		// in the correct order. ExitCode is already 0 (default).
		bRunGuiMode = false;
	}

	// Parse command line for initial path, test mode, and script
	FString InitialPath;
	// Key anchored with the switch prefix rather than a bare TEXT("Path="): FParse::Value matches
	// its key after any non-alphanumeric character (FCString::Strifind), so a bare key also
	// matches "-local-path=" and would hand the cloud suites the baseline test's directory to
	// write a build into. Both prefixes, matching ExtractInlineCryptoKeyArgs above.
	if (!FParse::Value(FCommandLine::Get(), TEXT("-Path="), InitialPath))
	{
		FParse::Value(FCommandLine::Get(), TEXT("/Path="), InitialPath);
	}
	// -DownloadPath is parsed per-mode rather than here. -DownloadBuild and -ExportAssets/
	// -ExportDeps already read it themselves, so a shared parse would have to validate for every
	// mode and would reject values those modes accept today.
	//
	// It also must not be folded into InitialPath: InitialPath goes to the viewer widget, which
	// auto-loads it as a container directory 0.1s after construction
	// (SIoStoreDependencyViewer::Construct) -- pointing that at a download root starts a load
	// nobody asked for, and in -Script mode whichever of it and the script's own first load lost
	// the race would fail to start and take the script down.

	FString ScriptPath;
	FParse::Value(FCommandLine::Get(), TEXT("Script="), ScriptPath);

	FString CryptoKeyFiles;
	FParse::Value(FCommandLine::Get(), TEXT("cryptokeys="), CryptoKeyFiles, /*bShouldStopOnSeparator*/ false);
	FString CryptoKeyError;
	bool bCryptoKeysValid = IoStoreConfig::SetCommandLineEncryptionKeys(CryptoKeyFiles, InlineCryptoKeys.Get(FString()), CryptoKeyError);
	if (bCryptoKeysValid && InlineCryptoKeys.IsSet() && InlineCryptoKeys->IsEmpty())
	{
		CryptoKeyError = TEXT("-cryptokey has no value; expected <GUID>:<base64 key>[,<GUID>:<base64 key>...]");
		bCryptoKeysValid = false;
	}

	if (!bCryptoKeysValid)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Invalid encryption key argument: %ls", *CryptoKeyError);
		ExitCode = 1;
		bRunGuiMode = false;
	}
	// Check for test mode
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestOnDemandToc")))
	{
		FString TestPath = InitialPath.IsEmpty() ? TEXT("D:\\Fortnite4\\CookedBuild\\WindowsClient\\FortniteGame\\Content\\Paks") : InitialPath;
		ExitCode = TestOnDemandTocLoading(TestPath) ? 0 : 1;
		bRunGuiMode = false;
	}
	// Check for cloud download test mode
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestCloudDownload")))
	{
		// Never return early from here -- the shutdown sequence at the end of this function
		// (RequestEngineExit, OnExit, Slate shutdown, AppPreExit, AppExit) has to run.
		//
		// -Path wins over -DownloadPath, which is the pre-existing precedence.
		const TCHAR* PathSource = TEXT("-Path");
		FString DownloadPath = InitialPath;
		if (DownloadPath.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("DownloadPath="), DownloadPath))
		{
			PathSource = TEXT("-DownloadPath");
		}

		// No default. This writes a whole build (150-200 GB), and every default it has had named
		// a directory under the workspace -- i.e. the source drive this guard exists to keep it
		// off. Making the caller say where is the only version of that with no wrong answer.
		bool bDownloadPathValid = !DownloadPath.IsEmpty();
		if (!bDownloadPathValid)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error,
				"-TestCloudDownload requires -DownloadPath=<dir> (or -Path=<dir>): it writes a whole "
				"build, 150-200 GB, and has no default.");
		}
		// Absolute only, and checked on the resolved value rather than on one flag: a relative
		// value resolves under the tool's binaries folder on the source drive rather than the
		// caller's directory.
		//
		// IsFullyQualifiedPath rather than FPaths::IsRelative, which accepts the drive-relative
		// "D:foo" form -- that resolves against the current directory on D, not D's root.
		else if (!IoStoreConfig::IsFullyQualifiedPath(DownloadPath))
		{
			bDownloadPathValid = false;
			UE_LOGF(LogIoStoreDependencyViewer, Error,
				"%ls='%ls' must be a full path; a relative one resolves under the tool's binaries folder on the source drive.",
				PathSource, *DownloadPath);
		}
		else
		{
			// The download passes --clean, so a caller-named directory must not be the one cleaned
			// -- -DownloadPath=D:\ would erase D:\. Append a leaf this mode owns, which is what the
			// computed default above already is.
			DownloadPath = FPaths::Combine(DownloadPath, TEXT("IoStoreDependencyViewer"), TEXT("TestDownload"));
		}

		const bool bPartialCloud = FParse::Param(FCommandLine::Get(), TEXT("partial"));
		ExitCode = (bDownloadPathValid && TestCloudDownload(DownloadPath, bPartialCloud)) ? 0 : 1;
		bRunGuiMode = false;
	}
	// Check for full cloud download test mode with specific parameters
	else if (FParse::Param(FCommandLine::Get(), TEXT("DownloadBuild")))
	{
		FString Namespace, Bucket, BuildId, DownloadPath;
		FParse::Value(FCommandLine::Get(), TEXT("namespace="), Namespace);
		FParse::Value(FCommandLine::Get(), TEXT("bucket="), Bucket);
		FParse::Value(FCommandLine::Get(), TEXT("BuildId="), BuildId);
		FParse::Value(FCommandLine::Get(), TEXT("DownloadPath="), DownloadPath);

		if (Namespace.IsEmpty() || Bucket.IsEmpty() || BuildId.IsEmpty())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "DownloadBuild requires: -namespace, -bucket, -BuildId");
			UE_LOGF(LogIoStoreDependencyViewer, Error, "Example: -DownloadBuild -namespace=fortnite.oplog -bucket=fortnitegame.staged-build.fortnite-dev-fn-40.windows-client -BuildId=09ad702765a4b9f4cbd7c521 -DownloadPath=Z:/Builds");
			ExitCode = 1;
		}
		// No default: this writes a whole build, and the default it had named a directory under
		// the workspace on the source drive.
		else if (!IoStoreConfig::IsFullyQualifiedPath(DownloadPath))
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error,
				"-DownloadBuild requires -DownloadPath=<full path>: it writes a whole build, "
				"150-200 GB, and has no default. Got '%ls'.", *DownloadPath);
			ExitCode = 1;
		}
		else
		{
			// -DownloadPath names the PARENT. TestCloudDownloadSpecific runs the download with
			// --clean, so handing it the caller's directory would erase it -- the example above
			// says Z:/Builds, and that would take all of Z:/Builds with it.
			// -partial was parsed nowhere on this path before, so it was silently ignored and
			// every -DownloadBuild pulled the whole payload.
			const bool bPartial = FParse::Param(FCommandLine::Get(), TEXT("partial"));
			const bool bDownloaded = TestCloudDownloadSpecific(Namespace, Bucket, BuildId,
				FPaths::Combine(DownloadPath, TEXT("IoStoreDependencyViewer"), TEXT("TestDownload")),
				bPartial);
			ExitCode = bDownloaded ? 0 : 1;
		}
		bRunGuiMode = false;
	}
	// Check for TOC to CSV test mode
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestTocToCSV")))
	{
		ExitCode = TestTocToCSVFromCommandLine() ? 0 : 1;
		bRunGuiMode = false;
	}
	// Check for baseline UCAS reading test
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestBaselineUcas")))
	{
		bool bSuccess = RunTestBaselineUcas();
		ExitCode = bSuccess ? 0 : 1;
		bRunGuiMode = false;
	}
	// Check for zen reader integration test
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestZenReaderIntegration")))
	{
		bool bSuccess = RunTestZenReaderIntegration();
		ExitCode = bSuccess ? 0 : 1;
		bRunGuiMode = false;
	}
	// Check for partial download test
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestPartialDownload")))
	{
		bool bSuccess = RunTestPartialDownload();
		ExitCode = bSuccess ? 0 : 1;
		bRunGuiMode = false;
	}
	// Synthetic unit tests for FAssetCollection's canonicalize + same-container-
	// preference invariants (the load-bearing properties of the 55220889 race fix).
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestAssetCollectionUnit")))
	{
		extern bool RunTestAssetCollectionUnit();
		bool bSuccess = RunTestAssetCollectionUnit();
		ExitCode = bSuccess ? 0 : 1;
		bRunGuiMode = false;
	}
	// Synthetic unit tests for the pak-to-pak dependency graph: edge derivation, the
	// .utoc/.uondemandtoc collapse, and cycle detection.
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestContainerGraphUnit")))
	{
		extern bool RunTestContainerGraphUnit();
		bool bSuccess = RunTestContainerGraphUnit();
		ExitCode = bSuccess ? 0 : 1;
		bRunGuiMode = false;
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestCryptoKeysUnit")))
	{
		ExitCode = RunTestCryptoKeysUnit() ? 0 : 1;
		bRunGuiMode = false;
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestPathGuardUnit")))
	{
		ExitCode = RunTestPathGuardUnit() ? 0 : 1;
		bRunGuiMode = false;
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestViewModelUnit")))
	{
		ExitCode = RunTestViewModelUnit() ? 0 : 1;
		bRunGuiMode = false;
	}
	// Pins that a container this tool cannot read is reported as a failure rather than
	// disappearing into an asset count that still looks like a whole build.
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestContainerLoadUnit")))
	{
		extern bool RunTestContainerLoadUnit();
		ExitCode = RunTestContainerLoadUnit() ? 0 : 1;
		bRunGuiMode = false;
	}
	// CLI: List buckets for a namespace
	else if (FParse::Param(FCommandLine::Get(), TEXT("ListBuckets")))
	{
		FString Namespace, OutputFile;
		FParse::Value(FCommandLine::Get(), TEXT("namespace="), Namespace);
		FParse::Value(FCommandLine::Get(), TEXT("output="), OutputFile);

		if (Namespace.IsEmpty())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-ListBuckets requires -namespace=<ns>");
			ExitCode = 1;
		}
		else
		{
			FString LZenExePath, LOidcExePath, LProxyUrl;
			IoStoreConfig::FindZenExePath(LZenExePath);
			IoStoreConfig::FindOidcTokenExePath(LOidcExePath, LZenExePath);
			LProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();

			TArray<IoStoreZenQuery::FCloudNamespace> Namespaces;
			FString ErrorMsg;
			if (!IoStoreZenQuery::QueryNamespaces(LZenExePath, LOidcExePath, LProxyUrl, Namespaces, ErrorMsg))
			{
				UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to query namespaces: %ls", *ErrorMsg);
				ExitCode = 1;
			}
			else
			{
				// Find matching namespace
				TArray<FString> Buckets;
				for (const auto& NS : Namespaces)
				{
					if (NS.Name == Namespace)
					{
						Buckets = NS.Buckets;
						break;
					}
				}

				if (Buckets.Num() == 0)
				{
					UE_LOGF(LogIoStoreDependencyViewer, Error, "Namespace '%ls' not found or has no buckets", *Namespace);
					ExitCode = 1;
				}
				else
				{
					// Build JSON
					TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
					RootObj->SetStringField(TEXT("namespace"), Namespace);
					TArray<TSharedPtr<FJsonValue>> BucketArray;
					for (const FString& Bucket : Buckets)
					{
						BucketArray.Add(MakeShared<FJsonValueString>(Bucket));
					}
					RootObj->SetArrayField(TEXT("buckets"), BucketArray);
					RootObj->SetNumberField(TEXT("count"), Buckets.Num());

					FString JsonString;
					TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
					FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
					Writer->Close();

					if (!OutputFile.IsEmpty())
					{
						if (FFileHelper::SaveStringToFile(JsonString, *OutputFile))
						{
							UE_LOGF(LogIoStoreDependencyViewer, Display, "Found %d buckets in namespace '%ls', wrote to: %ls", Buckets.Num(), *Namespace, *OutputFile);
						}
						else
						{
							UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to write buckets to: %ls", *OutputFile);
							ExitCode = 1;
						}
					}
					else
					{
						UE_LOGF(LogIoStoreDependencyViewer, Display, "Found %d buckets in namespace '%ls':", Buckets.Num(), *Namespace);
						for (const FString& Bucket : Buckets)
						{
							UE_LOGF(LogIoStoreDependencyViewer, Display, "  %ls", *Bucket);
						}
					}
				}
			}
		}
		bRunGuiMode = false;
	}
	// CLI: List cloud builds
	else if (FParse::Param(FCommandLine::Get(), TEXT("ListBuilds")))
	{
		FString Namespace, Filter, OutputFile, BucketFilter;
		FString SinceStr, BeforeStr;
		int32 MaxBuildsPerBucket = 0;
		int32 MinCL = 0, MaxCL = 0;
		FParse::Value(FCommandLine::Get(), TEXT("namespace="), Namespace);
		FParse::Value(FCommandLine::Get(), TEXT("filter="), Filter);
		FParse::Value(FCommandLine::Get(), TEXT("output="), OutputFile);
		FParse::Value(FCommandLine::Get(), TEXT("bucket="), BucketFilter);
		FParse::Value(FCommandLine::Get(), TEXT("max="), MaxBuildsPerBucket);
		FParse::Value(FCommandLine::Get(), TEXT("since="), SinceStr);
		FParse::Value(FCommandLine::Get(), TEXT("before="), BeforeStr);
		FParse::Value(FCommandLine::Get(), TEXT("minCL="), MinCL);
		FParse::Value(FCommandLine::Get(), TEXT("maxCL="), MaxCL);

		// Parse date filters. ParseIso8601 accepts full timestamps or YYYY-MM-DD.
		FDateTime SinceDate = FDateTime::MinValue();
		FDateTime BeforeDate = FDateTime::MaxValue();
		if (!SinceStr.IsEmpty() && !FDateTime::ParseIso8601(*SinceStr, SinceDate))
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-since must be ISO-8601 (e.g. 2026-01-01), got: %ls", *SinceStr);
			ExitCode = 1;
		}
		if (ExitCode == 0 && !BeforeStr.IsEmpty() && !FDateTime::ParseIso8601(*BeforeStr, BeforeDate))
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-before must be ISO-8601 (e.g. 2026-01-01), got: %ls", *BeforeStr);
			ExitCode = 1;
		}

		if (ExitCode == 0 && Namespace.IsEmpty())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-ListBuilds requires -namespace=<ns>");
			ExitCode = 1;
		}
		if (ExitCode == 0)
		{
			FString LZenExePath, LOidcExePath, LProxyUrl;
			IoStoreConfig::FindZenExePath(LZenExePath);
			IoStoreConfig::FindOidcTokenExePath(LOidcExePath, LZenExePath);
			LProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();

			TArray<IoStoreZenQuery::FCloudBuild> Builds;
			FString JsonString, ErrorMsg;
			if (!IoStoreZenQuery::QueryBuildsToJson(LZenExePath, LOidcExePath, LProxyUrl, Namespace, BucketFilter, MaxBuildsPerBucket, Builds, JsonString, ErrorMsg))
			{
				UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to query builds: %ls", *ErrorMsg);
				ExitCode = 1;
			}
			else
			{
				// Client-side filters: substring on name + date range + CL range.
				// Re-serialize if any of them actually trimmed the list.
				const int32 BeforeCount = Builds.Num();
				if (!Filter.IsEmpty())
				{
					Builds.RemoveAll([&Filter](const IoStoreZenQuery::FCloudBuild& B) {
						return !B.BuildName.Contains(Filter);
					});
				}
				if (SinceDate != FDateTime::MinValue() || BeforeDate != FDateTime::MaxValue())
				{
					Builds.RemoveAll([&SinceDate, &BeforeDate](const IoStoreZenQuery::FCloudBuild& B) {
						return B.CreatedAt < SinceDate || B.CreatedAt >= BeforeDate;
					});
				}
				if (MinCL > 0 || MaxCL > 0)
				{
					Builds.RemoveAll([MinCL, MaxCL](const IoStoreZenQuery::FCloudBuild& B) {
						const int32 CL = FCString::Atoi(*B.Changelist);
						if (MinCL > 0 && CL < MinCL) { return true; }
						if (MaxCL > 0 && CL > MaxCL) { return true; }
						return false;
					});
				}
				if (Builds.Num() != BeforeCount)
				{
					TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
					TArray<TSharedPtr<FJsonValue>> BuildArray;
					for (const auto& Build : Builds)
					{
						BuildArray.Add(MakeShared<FJsonValueObject>(IoStoreZenQuery::BuildToJsonObject(Build)));
					}
					RootObj->SetArrayField(TEXT("builds"), BuildArray);

					JsonString.Empty();
					TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
					FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
					Writer->Close();
				}

				if (!OutputFile.IsEmpty())
				{
					if (FFileHelper::SaveStringToFile(JsonString, *OutputFile))
					{
						UE_LOGF(LogIoStoreDependencyViewer, Display, "Wrote %d builds to: %ls", Builds.Num(), *OutputFile);
					}
					else
					{
						UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to write builds to: %ls", *OutputFile);
						ExitCode = 1;
					}
				}
				else
				{
					UE_LOGF(LogIoStoreDependencyViewer, Display, "%ls", *JsonString);
				}
			}
		}
		bRunGuiMode = false;
	}
	// CLI: Export assets or dependencies (shared setup)
	else if (FParse::Param(FCommandLine::Get(), TEXT("ExportAssets")) ||
			 FParse::Param(FCommandLine::Get(), TEXT("ExportDeps")) ||
			 FParse::Param(FCommandLine::Get(), TEXT("ExportContainerGraph")) ||
			 FParse::Param(FCommandLine::Get(), TEXT("ExportEdgeAssets")) ||
			 // Carries a value instead of being a bare switch, so Param never sees it. Leaving it out
			 // of this gate makes the run open the GUI and look like a slow export that never writes.
			 bHasContainerAssetsCommand)
	{
		bool bExportAssets = FParse::Param(FCommandLine::Get(), TEXT("ExportAssets"));
		const bool bExportContainerGraph = FParse::Param(FCommandLine::Get(), TEXT("ExportContainerGraph"));
		const bool bExportEdgeAssets = FParse::Param(FCommandLine::Get(), TEXT("ExportEdgeAssets"));
		FString EdgeFrom, EdgeTo;
		FParse::Value(FCommandLine::Get(), TEXT("from="), EdgeFrom);
		FParse::Value(FCommandLine::Get(), TEXT("to="), EdgeTo);

		// Reuses what the gate matched at a token boundary; a second FParse::Value here could
		// disagree with the gate and pick up the key from inside another argument's value.
		const FString& AssetsForContainer = ContainerAssetsProbe;
		const bool bExportContainerAssets = bHasContainerAssetsCommand;

		// Picking one direction is how the caller opts in to that direction in full: a base chunk
		// has a handful of outgoing references and over a million incoming ones.
		EContainerJustificationDirection ContainerDirection = EContainerJustificationDirection::Both;
		FString DirectionArg;
		if (FindSwitchValue(TEXT("direction="), DirectionArg))
		{
			if (DirectionArg.Equals(TEXT("outgoing"), ESearchCase::IgnoreCase))
			{
				ContainerDirection = EContainerJustificationDirection::Outgoing;
			}
			else if (DirectionArg.Equals(TEXT("incoming"), ESearchCase::IgnoreCase))
			{
				ContainerDirection = EContainerJustificationDirection::Incoming;
			}
			else if (!DirectionArg.Equals(TEXT("both"), ESearchCase::IgnoreCase))
			{
				UE_LOGF(LogIoStoreDependencyViewer, Warning,
					"Unknown -direction=%ls, expected outgoing, incoming or both. Using both.",
					*DirectionArg);
			}
		}
		FString IniPath, DirPath, OutputFile, RootPackage;
		FString CloudNamespace, CloudBucket, CloudBuildId, CloudDownloadPath;
		bool bPartial = FParse::Param(FCommandLine::Get(), TEXT("partial"));
		int32 Depth = -1;
		FParse::Value(FCommandLine::Get(), TEXT("ini="), IniPath);
		FParse::Value(FCommandLine::Get(), TEXT("path="), DirPath);
		FParse::Value(FCommandLine::Get(), TEXT("output="), OutputFile);
		FParse::Value(FCommandLine::Get(), TEXT("namespace="), CloudNamespace);
		FParse::Value(FCommandLine::Get(), TEXT("bucket="), CloudBucket);
		FParse::Value(FCommandLine::Get(), TEXT("BuildId="), CloudBuildId);
		FParse::Value(FCommandLine::Get(), TEXT("DownloadPath="), CloudDownloadPath);
		if (!bExportAssets)
		{
			FParse::Value(FCommandLine::Get(), TEXT("root="), RootPackage);
			FString DepthStr;
			if (FParse::Value(FCommandLine::Get(), TEXT("depth="), DepthStr))
			{
				Depth = FCString::Atoi(*DepthStr);
			}
		}

		bool bCloudDownload = !CloudNamespace.IsEmpty() && !CloudBucket.IsEmpty() && !CloudBuildId.IsEmpty();

		if (OutputFile.IsEmpty())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-%ls requires -output=<file>",
				bExportAssets ? TEXT("ExportAssets") : TEXT("ExportDeps"));
			ExitCode = 1;
		}
		else if (IniPath.IsEmpty() && DirPath.IsEmpty() && !bCloudDownload)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-%ls requires one of: -ini=<download.ini>, -path=<directory>, or -namespace= -bucket= -BuildId=",
				bExportAssets ? TEXT("ExportAssets") : TEXT("ExportDeps"));
			ExitCode = 1;
		}
		else
		{
			// Cloud download first if requested
			const bool bNeedsCloudDownload = bCloudDownload && IniPath.IsEmpty() && DirPath.IsEmpty();

			// No default: this writes a whole build, and the default it had named a directory
			// under the workspace on the source drive. Only the cloud path downloads -- exporting
			// from -path= or -ini= needs no download location.
			if (bNeedsCloudDownload && !IoStoreConfig::IsFullyQualifiedPath(CloudDownloadPath))
			{
				UE_LOGF(LogIoStoreDependencyViewer, Error,
					"-%ls from a cloud build requires -DownloadPath=<full path>: it writes a whole "
					"build, 150-200 GB, and has no default. Got '%ls'.",
					bExportAssets ? TEXT("ExportAssets") : TEXT("ExportDeps"), *CloudDownloadPath);
				ExitCode = 1;
			}
			else if (bNeedsCloudDownload)
			{
				// -DownloadPath names the PARENT. IoStoreZenQuery::DownloadBuild always passes
				// --clean, and download.ini is written into this directory too, so handing it the
				// caller's own directory would erase whatever else is in there.
				CloudDownloadPath = FPaths::Combine(CloudDownloadPath, TEXT("IoStoreDependencyViewer"), TEXT("CLIDownload"));

				FString LZenExePath, LOidcExePath, LProxyUrl;
				IoStoreConfig::FindZenExePath(LZenExePath);
				IoStoreConfig::FindOidcTokenExePath(LOidcExePath, LZenExePath);
				LProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();

				IoStoreZenQuery::FCloudBuild Build(TEXT("CLI-Build"), CloudBuildId, TEXT(""), CloudBucket, CloudNamespace, FDateTime::Now());

				FString DownloadError;
				UE_LOGF(LogIoStoreDependencyViewer, Display, "Downloading cloud build: %ls/%ls/%ls", *CloudNamespace, *CloudBucket, *CloudBuildId);
				if (!IoStoreZenQuery::DownloadBuild(LZenExePath, LOidcExePath, LProxyUrl, Build, CloudDownloadPath, bPartial, DownloadError))
				{
					UE_LOGF(LogIoStoreDependencyViewer, Error, "Cloud download failed: %ls", *DownloadError);
					ExitCode = 1;
				}
				else
				{
					// Write download.ini so LoadCloudBuild can find crypto.json
					IoStoreConfig::FCloudBuildConfig DlConfig;
					DlConfig.BuildName = FString::Printf(TEXT("CLI-%s"), *CloudBuildId);
					DlConfig.BuildId = CloudBuildId;
					DlConfig.Namespace = CloudNamespace;
					DlConfig.BucketId = CloudBucket;
					DlConfig.Host = IoStoreZenQuery::GetDefaultProxyUrl();
					DlConfig.bPartialDownload = bPartial;

					TArray<FString> PlatformDirs = IoStoreConfig::ScanPlatformDirectories(CloudDownloadPath);
					if (PlatformDirs.Num() > 0)
					{
						DlConfig.Platforms = FString::Join(PlatformDirs, TEXT(", "));
					}

					IoStoreConfig::WriteDownloadIni(CloudDownloadPath, DlConfig);

					// Use download.ini path so LoadCloudBuild handles crypto keys
					IniPath = FPaths::Combine(CloudDownloadPath, TEXT("download.ini"));
				}
			}

			if (ExitCode == 0)
			{
				// CLI path: no Slate, use FIoStoreLoader directly (console-log callbacks)
				TSharedPtr<FIoStoreLoader> Loader = MakeShared<FIoStoreLoader>();
				FLoadingProgressCallbacks Callbacks = FLoadingProgressCallbacks::CreateConsoleCallbacks();

				bool bLoaded = false;
				if (!IniPath.IsEmpty())
				{
					IoStoreConfig::FCloudBuildConfig Config;
					if (IoStoreConfig::ParseDownloadIni(IniPath, Config))
					{
						bLoaded = Loader->LoadCloudBuildSync(Config, Callbacks);
					}
				}
				else if (bCloudDownload)
				{
					IoStoreConfig::FCloudBuildConfig Config;
					Config.Namespace = CloudNamespace;
					Config.BucketId = CloudBucket;
					Config.BuildId = CloudBuildId;
					Config.Host = IoStoreZenQuery::GetDefaultProxyUrl();
					Config.DownloadDirectory = DirPath;
					Config.bPartialDownload = bPartial;
					bLoaded = Loader->LoadCloudBuildSync(Config, Callbacks);
				}
				else
				{
					bLoaded = Loader->LoadFromDirectorySync(DirPath, Callbacks);
				}

				if (bLoaded)
				{
					bool bExported = false;
					if (bExportEdgeAssets)
					{
						bExported = Loader->ExportEdgeAssetsToJsonSync(OutputFile, EdgeFrom, EdgeTo);
					}
					else if (bExportContainerAssets)
					{
						bExported = Loader->ExportContainerAssetsToJsonSync(
							OutputFile, AssetsForContainer, ContainerDirection);
					}
					else if (bExportContainerGraph)
					{
						bExported = Loader->ExportContainerGraphToJsonSync(OutputFile);
					}
					else if (bExportAssets)
					{
						bExported = Loader->ExportAssetsToJsonSync(OutputFile);
					}
					else
					{
						bExported = Loader->ExportDepsToJsonSync(OutputFile, RootPackage, Depth);
					}

					// A load that rejected containers still exports, and the file looks complete.
					// Fail the run unless the caller said a partial export is what they wanted,
					// so a script cannot mistake half a build for all of it.
					const FContainerLoadStats LoadStats = Loader->GetContainerLoadStats();
					const bool bAllowPartial = FParse::Param(FCommandLine::Get(), TEXT("AllowPartialLoad"));
					if (!LoadStats.IsComplete() && !bAllowPartial)
					{
						// Failed of Attempted, not "covers X of Y": a .uondemandtoc counts as one
						// failure when any container inside it fails, so Loaded understates what
						// the export actually holds and would read as a coverage figure.
						UE_LOGF(LogIoStoreDependencyViewer, Error,
							"%d of %d containers failed to load; see the PARTIAL LOAD reasons above. "
							"Pass -AllowPartialLoad to accept this, or use a build this tool can read in full.",
							LoadStats.Failed, LoadStats.Attempted);
						ExitCode = 1;
					}
					else
					{
						ExitCode = bExported ? 0 : 1;
					}
				}
				else
				{
					UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to load data");
					ExitCode = 1;
				}

				Loader.Reset();
			}
		}
		bRunGuiMode = false;
	}
	// A -List/-Export flag none of the branches above claimed would otherwise reach the GUI branch
	// and open a window that idles forever. Unattended that is indistinguishable from a slow
	// headless run -- the process is alive, uses a little CPU and writes nothing -- so it is worth
	// failing loudly here. Two ways in: a flag that carries a value where the gate only tests
	// FParse::Param, and a flag that simply does not exist.
	if (bRunGuiMode)
	{
		// FParse::Token, not a whitespace split: a quoted value such as -Path="D:/My Exports/x"
		// splits into bare words, and one of them starting with Export would reject a valid run.
		const TCHAR* Stream = FCommandLine::Get();
		FString Token;
		while (FParse::Token(Stream, Token, /*UseEscape=*/false))
		{
			const bool bLooksLikeFlag = Token.StartsWith(TEXT("-")) || Token.StartsWith(TEXT("/"));
			if (!bLooksLikeFlag)
			{
				continue;
			}

			const FString Flag = Token.RightChop(1);
			// Case-insensitive, matching how the switch parsing treats flags: -exportTypo must be
			// rejected too, not waved through into GUI mode.
			if (!Flag.StartsWith(TEXT("List"), ESearchCase::IgnoreCase)
				&& !Flag.StartsWith(TEXT("Export"), ESearchCase::IgnoreCase))
			{
				continue;
			}

			UE_LOGF(LogIoStoreDependencyViewer, Error,
				"Unrecognised command '%ls'. Valid: -ListBuckets, -ListBuilds, -ExportAssets, "
				"-ExportDeps, -ExportContainerGraph, -ExportEdgeAssets, "
				"-ExportContainerAssets=<container>. Run with no command for the GUI.",
				*Token);
			RequestEngineExit(TEXT("Unrecognised command"));
			FEngineLoop::AppPreExit();
			FEngineLoop::AppExit();
			return 1;
		}
	}

	// Run GUI mode if not in test mode
	if (bRunGuiMode)
	{
		// Initialize Slate application
		FSlateApplication::InitializeAsStandaloneApplication(GetStandardStandaloneRenderer());

		// Create main window as a TSharedPtr so we can reset it later
		TSharedPtr<SWindow> MainWindow = SNew(SWindow)
			.Title(FText::FromString(TEXT("IoStore Dependency Viewer")))
			.ClientSize(FVector2D(1600, 900))
			.SupportsMaximize(true)
			.SupportsMinimize(true);

		// Closing the main window must trigger engine exit so the main loop terminates
		// and runs the proper shutdown sequence (otherwise FAsyncWriter and other engine
		// runnable threads can stay alive, blocking process exit).
		MainWindow->SetOnWindowClosed(FOnWindowClosed::CreateLambda([](const TSharedRef<SWindow>&)
		{
			RequestEngineExit(TEXT("MainWindow closed"));
		}));

		// Create the dependency viewer widget
		TSharedPtr<SIoStoreDependencyViewer> ViewerWidget = SNew(SIoStoreDependencyViewer)
			.InitialPath(InitialPath);

		MainWindow->SetContent(ViewerWidget.ToSharedRef());

		// Show the window
		FSlateApplication::Get().AddWindow(MainWindow.ToSharedRef());

		// Create script runner if script was provided
		TUniquePtr<FIoStoreScriptRunner> ScriptRunner;
		bool bScriptLoadFailed = false;
		if (!ScriptPath.IsEmpty())
		{
			FIoStoreScript Script;
			FString ScriptError;
			if (FIoStoreScript::LoadFromFile(ScriptPath, Script, ScriptError))
			{
				ScriptRunner = MakeUnique<FIoStoreScriptRunner>(ViewerWidget, MainWindow, Script);
			}
			else
			{
				UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to load script: %ls", *ScriptError);
				ExitCode = 1;
				bScriptLoadFailed = true;
			}
		}

		// Run the main loop (skip if script failed to load)
		double LastTickTime = FPlatformTime::Seconds();
		while (!IsEngineExitRequested() && !bScriptLoadFailed)
		{
			BeginExitIfRequested();

			double CurrentTime = FPlatformTime::Seconds();
			float DeltaTime = static_cast<float>(CurrentTime - LastTickTime);
			LastTickTime = CurrentTime;

			// Tick script runner directly (not via FTSTicker to avoid re-entrancy
			// since FContainerLoadingProgress::TickUI() also calls FTSTicker::Tick())
			if (ScriptRunner.IsValid())
			{
				ScriptRunner->Tick(DeltaTime);
			}

			FSlateApplication::Get().PumpMessages();
			FSlateApplication::Get().Tick();
			FPlatformProcess::Sleep(0.01f);
		}

		// Capture script runner exit code before destroying it
		if (ScriptRunner.IsValid())
		{
			ExitCode = ScriptRunner->GetExitCode();
		}

		// Make sure any subsystem that polls IsEngineExitRequested() sees the exit even if we
		// got here via bScriptLoadFailed (which doesn't set it).
		if (!IsEngineExitRequested())
		{
			RequestEngineExit(TEXT("IoStoreDependencyViewer GUI shutdown"));
		}

		// CRITICAL: Destroy widgets BEFORE Slate shutdown to prevent ICU crash
		// Wait for any background tasks before destroying the widget
		if (ViewerWidget.IsValid())
		{
			ViewerWidget->WaitForBackgroundTask();
		}
		// Reset script runner first (it holds a TSharedPtr to the viewer widget)
		ScriptRunner.Reset();
		ViewerWidget.Reset();
		if (MainWindow.IsValid())
		{
			MainWindow->SetContent(SNullWidget::NullWidget);

			// Request destroy of the main window
			FSlateApplication::Get().RequestDestroyWindow(MainWindow.ToSharedRef());
		}

		// Pump messages multiple times to ensure full destruction
		for (int32 i = 0; i < 5; ++i)
		{
			FSlateApplication::Get().PumpMessages();
			FSlateApplication::Get().Tick();
			FPlatformProcess::Sleep(0.01f);
		}

		// Clear the window reference to force destruction
		MainWindow.Reset();

		// One final pump to clean up
		FSlateApplication::Get().PumpMessages();
		FSlateApplication::Get().Tick();
	}

	// Standard standalone-program shutdown sequence (matches SlateViewer):
	//   1. OnExit broadcast — gives subsystems a chance to clean up
	//   2. Slate shutdown — tears down windows / Slate threads
	//   3. UnloadModules — unloads any modules registered for shutdown
	//   4. AppPreExit — fires OnPreExit delegates
	//   5. AppExit — final cleanup, tears down GLog / FAsyncWriter / runnable threads
	// Skipping or reordering these can leave engine threads (e.g. FAsyncWriter::Run) alive,
	// which blocks process exit because the game thread waits for them at AppExit.
	if (!IsEngineExitRequested())
	{
		RequestEngineExit(TEXT("IoStoreDependencyViewer shutdown"));
	}
	FCoreDelegates::OnExit.Broadcast();

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Shutdown();
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Exiting with code: %d", ExitCode);

	FModuleManager::Get().UnloadModulesAtShutdown();
	FEngineLoop::AppPreExit();
	FEngineLoop::AppExit();

	return ExitCode;
}
