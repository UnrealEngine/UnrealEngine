// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreDependencyViewer.h"
#include "PartialDownloadPlatformFile.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"
#include "IO/IoStore.h"
#include "Serialization/JsonSerializer.h"
#include "IoStoreConfigHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogPartialDownloadTest, Log, All);

/**
 * Escape command-line arguments for safe shell execution
 * Handles Windows-style backslash escaping to prevent quote-breaking
 */
static FString EscapeCommandLineArgument(const FString& Argument)
{
	FString Result;
	Result.Reserve(Argument.Len() * 2);

	for (int32 i = 0; i < Argument.Len(); ++i)
	{
		int32 NumBackslashes = 0;

		// Count consecutive backslashes
		while (i < Argument.Len() && Argument[i] == TEXT('\\'))
		{
			++NumBackslashes;
			++i;
		}

		if (i == Argument.Len())
		{
			// Trailing backslashes before the closing quote - must be doubled
			for (int32 j = 0; j < NumBackslashes * 2; ++j)
			{
				Result.AppendChar(TEXT('\\'));
			}
			break;
		}
		else if (Argument[i] == TEXT('"'))
		{
			// Backslashes before a quote - double them and escape the quote
			// (numBackslashes * 2 + 1) backslashes, then the quote
			for (int32 j = 0; j < NumBackslashes * 2 + 1; ++j)
			{
				Result.AppendChar(TEXT('\\'));
			}
			Result.AppendChar(TEXT('"'));
		}
		else
		{
			// Normal character - backslashes are literal
			for (int32 j = 0; j < NumBackslashes; ++j)
			{
				Result.AppendChar(TEXT('\\'));
			}
			Result.AppendChar(Argument[i]);
		}
	}

	return Result;
}

/**
 * Test partial download functionality with command-line parameters
 * Usage: IoStoreDependencyViewer.exe -TestPartialDownload -Namespace="fortnite.oplog" -Bucket="fortnitegame.staged-build.fortnite-main.android-client" -BuildId="09c6562cc1b21dd2c0258ea5" -DownloadPath="D:/TestDownload"
 */
void TestPartialDownload()
{
	UE_LOG(LogPartialDownloadTest, Display, TEXT("=== Testing Partial Download Functionality ==="));

	// Parse command-line parameters
	FString Namespace;
	FString Bucket;
	FString BuildId;
	FString DownloadPath;

	if (!FParse::Value(FCommandLine::Get(), TEXT("Namespace="), Namespace))
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Missing required parameter: -Namespace"));
		UE_LOG(LogPartialDownloadTest, Display, TEXT("Usage: -TestPartialDownload -Namespace=\"fortnite.oplog\" -Bucket=\"fortnitegame.staged-build.fortnite-main.android-client\" -BuildId=\"09c6562cc1b21dd2c0258ea5\" -DownloadPath=\"D:/TestDownload\""));
		return;
	}

	if (!FParse::Value(FCommandLine::Get(), TEXT("Bucket="), Bucket))
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Missing required parameter: -Bucket"));
		return;
	}

	if (!FParse::Value(FCommandLine::Get(), TEXT("BuildId="), BuildId))
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Missing required parameter: -BuildId"));
		return;
	}

	if (!FParse::Value(FCommandLine::Get(), TEXT("DownloadPath="), DownloadPath))
	{
		// Default to temp directory
		DownloadPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("PartialDownloadTest"));
		UE_LOG(LogPartialDownloadTest, Warning, TEXT("No -DownloadPath specified, using default: %s"), *DownloadPath);
	}

	UE_LOG(LogPartialDownloadTest, Display, TEXT("Parameters:"));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Namespace: %s"), *Namespace);
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Bucket: %s"), *Bucket);
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  BuildId: %s"), *BuildId);
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  DownloadPath: %s"), *DownloadPath);

	// Step 1: Get zen.exe and oidc paths
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 1: Locating zen.exe and OidcToken.exe"));

	FString ZenExePath;
	FString OidcExePath;

	IoStoreConfig::FindZenExePath(ZenExePath);
	if (!IoStoreConfig::ValidateZenExe(ZenExePath, false))
	{
		return;
	}

	IoStoreConfig::FindOidcTokenExePath(OidcExePath, ZenExePath);

	if (!FPaths::FileExists(OidcExePath))
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("OidcToken.exe not found at: %s"), *OidcExePath);
		return;
	}

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  zen.exe: %s"), *ZenExePath);
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  OidcToken.exe: %s"), *OidcExePath);

	// Step 2: Create download directory
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 2: Creating download directory"));

	if (!IFileManager::Get().DirectoryExists(*DownloadPath))
	{
		if (!IFileManager::Get().MakeDirectory(*DownloadPath, true))
		{
			UE_LOG(LogPartialDownloadTest, Error, TEXT("Failed to create download directory: %s"), *DownloadPath);
			return;
		}
		UE_LOG(LogPartialDownloadTest, Display, TEXT("  Created: %s"), *DownloadPath);
	}
	else
	{
		UE_LOG(LogPartialDownloadTest, Display, TEXT("  Directory exists: %s"), *DownloadPath);
	}

	// Step 3: Download .utoc files (not .ucas - this simulates partial download mode)
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 3: Downloading .utoc files (partial download mode)"));

	FString ProxyUrl = TEXT("https://jupiter.devtools.epicgames.com");
	FString Wildcard = TEXT("*.utoc;*.uondemandtoc;*.umeta");

	// Pre-escape arguments to prevent command-line injection
	FString EscapedNamespace = EscapeCommandLineArgument(Namespace);
	FString EscapedBucket = EscapeCommandLineArgument(Bucket);
	FString EscapedBuildId = EscapeCommandLineArgument(BuildId);
	FString EscapedDownloadPath = EscapeCommandLineArgument(DownloadPath);
	FString EscapedProxyUrl = EscapeCommandLineArgument(ProxyUrl);
	FString EscapedOidcExePath = EscapeCommandLineArgument(OidcExePath);

	FString DownloadCommand = FString::Printf(
		TEXT("builds download --namespace=\"%s\" --bucket=\"%s\" --build-id=\"%s\" --local-path=\"%s\" --host=\"%s\" --oidctoken-exe-path=\"%s\" --wildcard=\"%s\" --clean --enable-scavenge --verbose"),
		*EscapedNamespace,
		*EscapedBucket,
		*EscapedBuildId,
		*EscapedDownloadPath,
		*EscapedProxyUrl,
		*EscapedOidcExePath,
		*Wildcard
	);

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Running: zen.exe %s"), *DownloadCommand);

	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Failed to create pipe"));
		return;
	}

	FProcHandle ProcHandle = FPlatformProcess::CreateProc(
		*ZenExePath,
		*DownloadCommand,
		false,
		true,
		true,
		nullptr,
		0,
		nullptr,
		WritePipe,
		ReadPipe
	);

	if (!ProcHandle.IsValid())
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Failed to launch zen.exe"));
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
		return;
	}

	// Close parent's write pipe
	FPlatformProcess::ClosePipe(0, WritePipe);

	// Wait for download to complete
	FString DownloadOutput;
	double StartTime = FPlatformTime::Seconds();
	const double TimeoutSeconds = 300.0; // 5 minutes

	while (FPlatformProcess::IsProcRunning(ProcHandle))
	{
		double ElapsedTime = FPlatformTime::Seconds() - StartTime;
		if (ElapsedTime > TimeoutSeconds)
		{
			UE_LOG(LogPartialDownloadTest, Error, TEXT("Download timed out after %.1f seconds"), ElapsedTime);
			FPlatformProcess::TerminateProc(ProcHandle, true);
			FPlatformProcess::ClosePipe(ReadPipe, 0);
			FPlatformProcess::CloseProc(ProcHandle);
			return;
		}

		FString Output = FPlatformProcess::ReadPipe(ReadPipe);
		if (!Output.IsEmpty())
		{
			DownloadOutput += Output;
			// Cap output size to prevent unbounded memory growth with --verbose flag
			const int32 MaxOutputSize = 50000;
			if (DownloadOutput.Len() > MaxOutputSize)
			{
				DownloadOutput = DownloadOutput.Right(MaxOutputSize);
			}
			UE_LOG(LogPartialDownloadTest, Display, TEXT("  %s"), *Output.TrimStartAndEnd());
		}
		FPlatformProcess::Sleep(0.1f);
	}

	// Final read
	FString FinalOutput = FPlatformProcess::ReadPipe(ReadPipe);
	DownloadOutput += FinalOutput;
	const int32 MaxOutputSize = 50000;
	if (DownloadOutput.Len() > MaxOutputSize)
	{
		DownloadOutput = DownloadOutput.Right(MaxOutputSize);
	}
	FPlatformProcess::ClosePipe(ReadPipe, 0);

	int32 DownloadExitCode = 0;
	FPlatformProcess::GetProcReturnCode(ProcHandle, &DownloadExitCode);
	FPlatformProcess::CloseProc(ProcHandle);

	if (DownloadExitCode != 0)
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Download failed with exit code: %d"), DownloadExitCode);
		return;
	}

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Download completed successfully"));

	// Step 4: Verify .utoc files were downloaded
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 4: Verifying downloaded files"));

	TArray<FString> UtocFiles;
	IFileManager::Get().FindFilesRecursive(UtocFiles, *DownloadPath, TEXT("*.utoc"), true, false);

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Found %d .utoc files"), UtocFiles.Num());
	for (const FString& UtocFile : UtocFiles)
	{
		UE_LOG(LogPartialDownloadTest, Display, TEXT("    %s"), *UtocFile);
	}

	if (UtocFiles.Num() == 0)
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("No .utoc files found!"));
		return;
	}

	// Verify no .ucas files were downloaded (we're in partial mode)
	TArray<FString> UcasFiles;
	IFileManager::Get().FindFilesRecursive(UcasFiles, *DownloadPath, TEXT("*.ucas"), true, false);
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Found %d .ucas files (should be 0 for partial download)"), UcasFiles.Num());

	// Step 5: Initialize partial download platform file
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 5: Initializing partial download system"));

	// Save the original platform file so we can restore it later
	IPlatformFile* OriginalPlatformFile = &FPlatformFileManager::Get().GetPlatformFile();

	TSharedPtr<FPartialDownloadPlatformFile> PartialDownloadPlatformFile = MakeShared<FPartialDownloadPlatformFile>();

	// Initialize with current physical platform file
	IPlatformFile& PhysicalPlatform = *OriginalPlatformFile;
	PartialDownloadPlatformFile->Initialize(&PhysicalPlatform, TEXT(""));

	// Initialize partial download settings
	if (!PartialDownloadPlatformFile->InitializePartialDownload(
		DownloadPath,
		ZenExePath,
		OidcExePath,
		Namespace,
		Bucket,
		BuildId,
		ProxyUrl))
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Failed to initialize partial download system"));
		return;
	}

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Partial download system initialized"));

	// Step 6: Parse all .utoc files to build block maps
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 6: Parsing .utoc files to build block maps"));

	PartialDownloadPlatformFile->ParseTocFiles();

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  TOC files parsed successfully"));

	// Step 7: Install as the topmost platform file
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 7: Installing partial download platform file"));

	FPlatformFileManager::Get().SetPlatformFile(*PartialDownloadPlatformFile);

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Platform file installed"));

	// Step 8: Load containers (this will trigger on-demand block fetching)
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 8: Loading containers (will trigger on-demand block fetching)"));

	int32 ContainersLoaded = 0;
	int32 ChunksLoaded = 0;

	// Keep readers alive in a list so they can be properly destroyed before cleanup
	TArray<TUniquePtr<FIoStoreReader>> Readers;

	for (const FString& UtocFile : UtocFiles)
	{
		UE_LOG(LogPartialDownloadTest, Display, TEXT("  Loading container: %s"), *UtocFile);

		// Create IoStoreReader
		TUniquePtr<FIoStoreReader> Reader = MakeUnique<FIoStoreReader>();

		// FIoStoreReader::Initialize expects path WITHOUT .utoc extension (it adds it automatically)
		FString ContainerPath = UtocFile;
		if (ContainerPath.EndsWith(TEXT(".utoc")))
		{
			ContainerPath = ContainerPath.LeftChop(5); // Remove ".utoc"
		}

		FIoStatus Status = Reader->Initialize(*ContainerPath, TMap<FGuid, FAES::FAESKey>());

		if (!Status.IsOk())
		{
			UE_LOG(LogPartialDownloadTest, Warning, TEXT("    Failed to initialize reader: %s"), *Status.ToString());
			continue;
		}

		ContainersLoaded++;

		// Try to read some chunks to trigger block downloading
		int32 ChunkCount = 0;
		Reader->EnumerateChunks([&](const FIoStoreTocChunkInfo& ChunkInfo) -> bool
		{
			ChunkCount++;

			// Read first 5 chunks from each container to test partial download
			if (ChunkCount <= 5)
			{
				UE_LOG(LogPartialDownloadTest, Display, TEXT("    Reading chunk %d (ID: %s, Size: %lld)"),
					ChunkCount, *LexToString(ChunkInfo.Id), ChunkInfo.Size);

				FIoReadOptions ReadOptions;
				TIoStatusOr<FIoBuffer> Result = Reader->Read(ChunkInfo.Id, ReadOptions);

				if (Result.IsOk())
				{
					ChunksLoaded++;
					UE_LOG(LogPartialDownloadTest, Display, TEXT("      Successfully read %lld bytes"), Result.ValueOrDie().DataSize());
				}
				else
				{
					UE_LOG(LogPartialDownloadTest, Warning, TEXT("      Failed to read chunk: %s"), *Result.Status().ToString());
				}
			}

			return true; // Continue enumeration
		});

		UE_LOG(LogPartialDownloadTest, Display, TEXT("    Container has %d total chunks"), ChunkCount);

		// Keep the reader alive for now
		Readers.Add(MoveTemp(Reader));

		// Only test first 3 containers to keep test time reasonable
		if (Readers.Num() >= 3)
		{
			UE_LOG(LogPartialDownloadTest, Display, TEXT("  (Limiting test to first 3 valid containers for performance)"));
			break;
		}
	}

	// Step 9: Verify results
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 9: Test Results"));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Containers loaded: %d / %d"), ContainersLoaded, UtocFiles.Num());
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Chunks successfully read: %d"), ChunksLoaded);

	// Check if any .ucas files were created by partial downloads
	UcasFiles.Reset();
	IFileManager::Get().FindFilesRecursive(UcasFiles, *DownloadPath, TEXT("*.ucas"), true, false);
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  .ucas files created by partial download: %d"), UcasFiles.Num());

	if (UcasFiles.Num() > 0)
	{
		for (const FString& UcasFile : UcasFiles)
		{
			int64 FileSize = IFileManager::Get().FileSize(*UcasFile);
			UE_LOG(LogPartialDownloadTest, Display, TEXT("    %s (%lld bytes)"), *UcasFile, FileSize);
		}
	}

	// Final verdict
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	if (ContainersLoaded > 0 && ChunksLoaded > 0)
	{
		UE_LOG(LogPartialDownloadTest, Display, TEXT("=== TEST PASSED ==="));
		UE_LOG(LogPartialDownloadTest, Display, TEXT("Partial download system is working correctly!"));
	}
	else
	{
		UE_LOG(LogPartialDownloadTest, Error, TEXT("=== TEST FAILED ==="));
		UE_LOG(LogPartialDownloadTest, Error, TEXT("Partial download system did not load containers or chunks successfully"));
	}

	// Step 10: Cleanup - must be done in correct order to avoid crashes
	UE_LOG(LogPartialDownloadTest, Display, TEXT(""));
	UE_LOG(LogPartialDownloadTest, Display, TEXT("Step 10: Cleanup"));

	// First: Destroy all IoStoreReaders to complete any pending async I/O
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Destroying IoStoreReaders and waiting for async I/O..."));
	Readers.Reset();

	// Give async tasks a moment to complete
	FPlatformProcess::Sleep(0.5f);

	// Second: Restore the original platform file
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Restoring original platform file..."));
	FPlatformFileManager::Get().SetPlatformFile(*OriginalPlatformFile);

	// Third: Let the platform file be destroyed (destructor will shutdown coordinator)
	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Destroying platform file (coordinator shutdown happens in destructor)..."));
	PartialDownloadPlatformFile.Reset();

	UE_LOG(LogPartialDownloadTest, Display, TEXT("  Cleanup complete"));
}
