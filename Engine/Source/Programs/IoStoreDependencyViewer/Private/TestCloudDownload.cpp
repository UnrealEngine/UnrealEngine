// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreDependencyViewer.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformFileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "IO/IoStore.h"
#include "IO/IoDispatcher.h"

/**
 * Escapes a string for safe use as a command-line argument value on Windows.
 * Implements proper Windows/CRT CommandLineToArgvW escaping rules:
 * - Sequences of backslashes before quotes must be doubled, then the quote escaped
 * - Trailing backslashes (before closing quote) must be doubled
 * - Other backslashes are literal
 *
 * This prevents argument injection via embedded quotes and handles edge cases like:
 * - C:\temp\ → C:\temp\\ (trailing backslash doubled)
 * - C:\test"file → C:\test\"file (quote escaped)
 * - C:\path\"name → C:\path\\\"name (backslash before quote doubled + quote escaped)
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

int32 RunZenCommand(const FString& ZenExePath, const FString& Command, FString& OutResult)
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Running zen.exe: %s"), *Command);

	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to create pipe for zen.exe process (platform limitation or resource exhaustion)"));
		return -1;
	}

	FProcHandle ProcHandle = FPlatformProcess::CreateProc(
		*ZenExePath,
		*Command,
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
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to launch zen.exe"));
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
		return -1;
	}

	// Close parent's copy of write pipe - child has its own copy
	// This ensures proper EOF detection when child closes its write handle
	FPlatformProcess::ClosePipe(0, WritePipe);

	// Track progress
	double StartTime = FPlatformTime::Seconds();
	double LastProgressTime = StartTime;
	int32 ProgressCounter = 0;
	int32 LastKnownPercentage = 0;

	// Timeout for zen.exe operations (2 hours for large cloud downloads)
	const double TimeoutSeconds = 2.0 * 60.0 * 60.0;  // 2 hours

	// Wait for process to complete (with timeout to prevent indefinite hangs)
	while (FPlatformProcess::IsProcRunning(ProcHandle))
	{
		FPlatformProcess::Sleep(0.1f);

		// Check for timeout to prevent indefinite hangs
		double CurrentTime = FPlatformTime::Seconds();
		double ElapsedTime = CurrentTime - StartTime;
		if (ElapsedTime > TimeoutSeconds)
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("zen.exe operation timed out after %.0f seconds (%.1f hours)"),
				ElapsedTime, ElapsedTime / 3600.0);
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Terminating zen.exe process to prevent indefinite hang"));

			// Terminate the process
			FPlatformProcess::TerminateProc(ProcHandle, true);
			FPlatformProcess::ClosePipe(ReadPipe, 0);  // WritePipe already closed
			FPlatformProcess::CloseProc(ProcHandle);

			return -1;  // Return error code
		}

		// Read output
		FString NewOutput = FPlatformProcess::ReadPipe(ReadPipe);
		if (!NewOutput.IsEmpty())
		{
			OutResult += NewOutput;
			// Limit OutResult size to prevent OOM on very verbose/long-running commands
			// Keep only the last 100KB of output (approximately 50,000 characters)
			const int32 MaxOutputSize = 50000;
			if (OutResult.Len() > MaxOutputSize)
			{
				OutResult = OutResult.Right(MaxOutputSize);
			}
			// Use Display level so output is visible
			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("%s"), *NewOutput.TrimStartAndEnd());
			LastProgressTime = CurrentTime;
			ProgressCounter = 0;

			// Try to parse percentage from zen.exe output
			// Format: "Writing chunks    27% (40.3s): ..."
			int32 PercentIndex = NewOutput.Find(TEXT("%"));
			if (PercentIndex != INDEX_NONE && PercentIndex > 0)
			{
				// Search backwards for the percentage number
				int32 StartIndex = PercentIndex - 1;
				while (StartIndex > 0 && (FChar::IsDigit(NewOutput[StartIndex]) || FChar::IsWhitespace(NewOutput[StartIndex])))
				{
					StartIndex--;
				}
				StartIndex++; // Move back to first digit

				FString PercentStr = NewOutput.Mid(StartIndex, PercentIndex - StartIndex).TrimStartAndEnd();
				if (!PercentStr.IsEmpty() && PercentStr.IsNumeric())
				{
					LastKnownPercentage = FCString::Atoi(*PercentStr);
				}
			}
		}
		else
		{
			// Show progress indicator if no output for a while
			// CurrentTime already declared above for timeout check
			if (CurrentTime - LastProgressTime > 5.0)
			{
				int32 ElapsedSeconds = (int32)(CurrentTime - StartTime);
				int32 Minutes = ElapsedSeconds / 60;
				int32 Seconds = ElapsedSeconds % 60;

				const TCHAR* AnimChars[] = { TEXT("|"), TEXT("/"), TEXT("-"), TEXT("\\") };
				if (LastKnownPercentage > 0)
				{
					UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  %s %d%% - Still working... %02d:%02d elapsed"),
						AnimChars[ProgressCounter % 4], LastKnownPercentage, Minutes, Seconds);
				}
				else
				{
					UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  %s Still working... %02d:%02d elapsed"),
						AnimChars[ProgressCounter % 4], Minutes, Seconds);
				}

				LastProgressTime = CurrentTime;
				ProgressCounter++;
			}
		}
	}

	// Read any remaining output
	FString FinalOutput = FPlatformProcess::ReadPipe(ReadPipe);
	if (!FinalOutput.IsEmpty())
	{
		OutResult += FinalOutput;
		// Apply same size limit to final output
		const int32 MaxOutputSize = 50000;
		if (OutResult.Len() > MaxOutputSize)
		{
			OutResult = OutResult.Right(MaxOutputSize);
		}
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("%s"), *FinalOutput.TrimStartAndEnd());
	}

	int32 ReturnCode = 0;
	FPlatformProcess::GetProcReturnCode(ProcHandle, &ReturnCode);

	double TotalTime = FPlatformTime::Seconds() - StartTime;
	int32 TotalMinutes = (int32)TotalTime / 60;
	int32 TotalSeconds = (int32)TotalTime % 60;
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("zen.exe completed in %02d:%02d (exit code: %d)"),
		TotalMinutes, TotalSeconds, ReturnCode);

	FPlatformProcess::CloseProc(ProcHandle);
	FPlatformProcess::ClosePipe(ReadPipe, 0);  // WritePipe already closed

	return ReturnCode;
}

void TestCloudDownload(const FString& DownloadPath)
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== Testing Cloud Download ==="));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Download Path: %s"), *DownloadPath);

	// Get zen.exe path - check for custom path in config first
	FString ZenExePath;
	FString CustomZenPath;
	if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("ZenExePath"), CustomZenPath, GEngineIni))
	{
		ZenExePath = FPaths::ConvertRelativePathToFull(CustomZenPath);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Using custom zen.exe path from config: %s"), *ZenExePath);
	}
	else
	{
		// Default: relative to current executable
		FString ExeDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
		ZenExePath = FPaths::Combine(ExeDir, TEXT("zen.exe"));
	}

	// Get OidcToken.exe path relative to current executable
	// Use standard Engine layout: ../DotNET/OidcToken/win-x64/ (same as SCloudDownloadDialog and TestCloudDownloadSpecific)
	FString OidcExePath = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPlatformProcess::BaseDir(), TEXT(".."), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe")));

	// Load Engine.ini to get host URL from [StorageServers] Cloud setting
	FString ProxyUrl;
	// Read Cloud setting from [StorageServers] section
	FString CloudSetting;
	if (GConfig && GConfig->GetString(TEXT("StorageServers"), TEXT("Cloud"), CloudSetting, GEngineIni))
	{
		// Parse the Host= field from the Cloud setting
		int32 HostStartIdx = CloudSetting.Find(TEXT("Host=\""));
		if (HostStartIdx != INDEX_NONE)
		{
			HostStartIdx += 6; // Skip 'Host="'
			int32 HostEndIdx = CloudSetting.Find(TEXT("\""), ESearchCase::IgnoreCase, ESearchDir::FromStart, HostStartIdx);
			if (HostEndIdx != INDEX_NONE)
			{
				FString HostUrls = CloudSetting.Mid(HostStartIdx, HostEndIdx - HostStartIdx);
				// Split by semicolon and use first URL
				TArray<FString> Urls;
				HostUrls.ParseIntoArray(Urls, TEXT(";"));
				if (Urls.Num() > 0)
				{
					ProxyUrl = Urls[0];
				}
			}
		}
	}

	// Fallback to default if not found
	if (ProxyUrl.IsEmpty())
	{
		ProxyUrl = TEXT("https://jupiter.devtools.epicgames.com");
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Settings:"));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  ZenExe: %s"), *ZenExePath);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  OidcExe: %s"), *OidcExePath);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Host: %s"), *ProxyUrl);

	// Validate zen.exe exists
	if (!FPaths::FileExists(ZenExePath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("zen.exe not found at: %s"), *ZenExePath);
		return;
	}

	if (!FPaths::FileExists(OidcExePath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("OidcToken.exe not found at: %s"), *OidcExePath);
		return;
	}

	// Ensure intermediate directory exists before creating temp file paths
	FString IntermediateDir = FPaths::ProjectIntermediateDir();
	if (!IFileManager::Get().DirectoryExists(*IntermediateDir))
	{
		IFileManager::Get().MakeDirectory(*IntermediateDir, true);
	}

	// Query namespaces from zen.exe
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Querying namespaces..."));
	FString NamespacesResultPath = FPaths::CreateTempFilename(*IntermediateDir, TEXT("namespaces_"), TEXT(".json"));
	FString NamespacesCommand = FString::Printf(
		TEXT("builds list-namespaces --recursive --host \"%s\" --oidctoken-exe-path \"%s\" --result-path \"%s\""),
		*EscapeCommandLineArgument(ProxyUrl),
		*EscapeCommandLineArgument(OidcExePath),
		*EscapeCommandLineArgument(NamespacesResultPath)
	);

	FString NamespacesResult;
	int32 NamespacesExitCode = RunZenCommand(ZenExePath, NamespacesCommand, NamespacesResult);

	if (NamespacesExitCode != 0 || !FPaths::FileExists(NamespacesResultPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to query namespaces. Exit code: %d"), NamespacesExitCode);
		IFileManager::Get().Delete(*NamespacesResultPath);
		return;
	}

	// Parse namespaces
	FString NamespacesJsonString;
	if (!FFileHelper::LoadFileToString(NamespacesJsonString, *NamespacesResultPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to read namespaces result file"));
		IFileManager::Get().Delete(*NamespacesResultPath);
		return;
	}

	TSharedPtr<FJsonObject> NamespacesJsonObject;
	TSharedRef<TJsonReader<>> NamespacesReader = TJsonReaderFactory<>::Create(NamespacesJsonString);

	TArray<FString> Namespaces;
	if (FJsonSerializer::Deserialize(NamespacesReader, NamespacesJsonObject) && NamespacesJsonObject.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* NamespaceResults;
		if (NamespacesJsonObject->TryGetArrayField(TEXT("results"), NamespaceResults))
		{
			for (const TSharedPtr<FJsonValue>& ResultValue : *NamespaceResults)
			{
				const TSharedPtr<FJsonObject>* ResultObj;
				if (ResultValue->TryGetObject(ResultObj))
				{
					FString NamespaceName;
					if ((*ResultObj)->TryGetStringField(TEXT("name"), NamespaceName))
					{
						Namespaces.Add(NamespaceName);
					}
				}
			}
		}
	}

	// Cleanup
	IFileManager::Get().Delete(*NamespacesResultPath);

	if (Namespaces.Num() == 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("No namespaces found"));
		return;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d namespaces"), Namespaces.Num());

	// Use first namespace
	FString Namespace = Namespaces[0];
	FString BuildType = TEXT("staged-build");

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Using namespace: %s, build type: %s"), *Namespace, *BuildType);

	// Query builds
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Querying available builds..."));

	// Create query JSON
	FString BucketRegex = FString::Printf(TEXT("fortnitegame.%s.*"), *BuildType.ToLower());

	TSharedPtr<FJsonObject> QueryObject = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> CreatedAtQuery = MakeShared<FJsonObject>();

	// Query builds from last 7 days
	FDateTime WeekAgo = FDateTime::UtcNow() - FTimespan::FromDays(7);
	CreatedAtQuery->SetStringField(TEXT("$gte"), WeekAgo.ToIso8601());

	TSharedPtr<FJsonObject> RootQuery = MakeShared<FJsonObject>();
	// Use camelCase field name to match backend JSON schema and result parsing (line 437)
	RootQuery->SetObjectField(TEXT("createdAt"), CreatedAtQuery);

	QueryObject->SetObjectField(TEXT("query"), RootQuery);
	QueryObject->SetStringField(TEXT("bucketRegex"), BucketRegex);

	TSharedPtr<FJsonObject> Options = MakeShared<FJsonObject>();
	Options->SetNumberField(TEXT("max"), 50000);
	Options->SetNumberField(TEXT("limit"), 100);  // Limit to 100 for test
	QueryObject->SetObjectField(TEXT("options"), Options);

	FString QueryJsonString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&QueryJsonString);
	FJsonSerializer::Serialize(QueryObject.ToSharedRef(), Writer);

	// Write query to temp file
	FString QueryPath = FPaths::CreateTempFilename(*IntermediateDir, TEXT("query_"), TEXT(".json"));
	if (!FFileHelper::SaveStringToFile(QueryJsonString, *QueryPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to write query file to: %s (check permissions, disk space, or sandbox restrictions)"), *QueryPath);
		return;
	}

	// Run zen.exe to query builds
	FString TempResultPath = FPaths::CreateTempFilename(*IntermediateDir, TEXT("builds_"), TEXT(".json"));
	FString Command = FString::Printf(
		TEXT("builds list --namespace=\"%s\" --query-path \"%s\" --host \"%s\" --oidctoken-exe-path \"%s\" --result-path \"%s\""),
		*EscapeCommandLineArgument(Namespace),
		*EscapeCommandLineArgument(QueryPath),
		*EscapeCommandLineArgument(ProxyUrl),
		*EscapeCommandLineArgument(OidcExePath),
		*EscapeCommandLineArgument(TempResultPath)
	);

	FString Result;
	int32 ExitCode = RunZenCommand(ZenExePath, Command, Result);

	// Cleanup query file
	IFileManager::Get().Delete(*QueryPath);

	if (ExitCode != 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to query builds. Exit code: %d"), ExitCode);
		IFileManager::Get().Delete(*TempResultPath);
		return;
	}

	// Parse results
	FString JsonString;
	if (!FFileHelper::LoadFileToString(JsonString, *TempResultPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to read build result file"));
		IFileManager::Get().Delete(*TempResultPath);
		return;
	}

	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);

	if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to parse JSON result"));
		IFileManager::Get().Delete(*TempResultPath);
		return;
	}

	// Find latest build
	FString LatestBuildId, LatestBucketId, LatestBuildName;
	FDateTime LatestDate = FDateTime::MinValue();

	TMap<FString, TArray<FString>> BuildGroups; // BuildGroup -> list of bucket IDs

	const TArray<TSharedPtr<FJsonValue>>* Results;
	if (JsonObject->TryGetArrayField(TEXT("results"), Results))
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d build entries"), Results->Num());

		for (const TSharedPtr<FJsonValue>& ResultValue : *Results)
		{
			const TSharedPtr<FJsonObject>* ResultObj;
			if (ResultValue->TryGetObject(ResultObj))
			{
				FString BuildId, BucketId;
				(*ResultObj)->TryGetStringField(TEXT("buildId"), BuildId);
				(*ResultObj)->TryGetStringField(TEXT("bucketId"), BucketId);

				const TSharedPtr<FJsonObject>* MetadataObj;
				if ((*ResultObj)->TryGetObjectField(TEXT("metadata"), MetadataObj))
				{
					FString BuildGroup;
					(*MetadataObj)->TryGetStringField(TEXT("buildgroup"), BuildGroup);

					FString CreatedAtStr;
					(*MetadataObj)->TryGetStringField(TEXT("createdAt"), CreatedAtStr);
					FDateTime CreatedAt;
					FDateTime::ParseIso8601(*CreatedAtStr, CreatedAt);

					if (!BuildGroup.IsEmpty() && CreatedAt > LatestDate)
					{
						LatestDate = CreatedAt;
						LatestBuildId = BuildId;
						LatestBucketId = BucketId;
						LatestBuildName = BuildGroup;
					}
				}
			}
		}
	}

	// Cleanup
	IFileManager::Get().Delete(*TempResultPath);

	if (LatestBuildId.IsEmpty())
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("No builds found"));
		return;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Latest build: %s (ID: %s, Date: %s)"),
		*LatestBuildName, *LatestBuildId, *LatestDate.ToString());

	// Download the build
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Downloading build to: %s"), *DownloadPath);

	// Create download directory
	if (!IFileManager::Get().DirectoryExists(*DownloadPath))
	{
		if (!IFileManager::Get().MakeDirectory(*DownloadPath, true))
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to create download directory: %s (check permissions, disk space, or path validity)"), *DownloadPath);
			return;
		}
	}

	// Build download command - download .utoc, .ucas, .uondemandtoc, and .umeta files
	// .ucas files contain the actual chunk data that .utoc files reference
	Command = FString::Printf(
		TEXT("builds download --namespace=\"%s\" --bucket=\"%s\" --build-id=\"%s\" --local-path=\"%s\" --host \"%s\" --oidctoken-exe-path \"%s\" --wildcard=\"*.utoc;*.ucas;*.uondemandtoc;*.umeta\" --clean --verbose"),
		*EscapeCommandLineArgument(Namespace),
		*EscapeCommandLineArgument(LatestBucketId),
		*EscapeCommandLineArgument(LatestBuildId),
		*EscapeCommandLineArgument(DownloadPath),
		*EscapeCommandLineArgument(ProxyUrl),
		*EscapeCommandLineArgument(OidcExePath)
	);

	Result.Empty();
	ExitCode = RunZenCommand(ZenExePath, Command, Result);

	if (ExitCode != 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Download failed. Exit code: %d"), ExitCode);
		return;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== Cloud Download Test Completed Successfully ==="));
}

// Test function that exercises the SAME loading code path as SIoStoreDependencyViewer
// This uses the same APIs in the same order to catch any issues
bool TestLoadFromDirectory(const FString& DirectoryPath)
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Testing container loading from: %s"), *DirectoryPath);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// Step 1: Load .umeta files (same as SIoStoreDependencyViewer::LoadMetaData)
	TArray<FString> MetaFiles;
	PlatformFile.FindFilesRecursively(MetaFiles, *DirectoryPath, TEXT(".umeta"));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .umeta files"), MetaFiles.Num());

	// Step 2: Load .utoc files (same as SIoStoreDependencyViewer::LoadAllContainersWithProgress)
	TArray<FString> TocFiles;
	PlatformFile.FindFilesRecursively(TocFiles, *DirectoryPath, TEXT(".utoc"));

	if (TocFiles.Num() == 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("No .utoc files found"));
		return false;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .utoc files"), TocFiles.Num());

	// Load each container using the SAME code path
	int32 TotalChunks = 0;
	for (const FString& TocFile : TocFiles)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading container: %s"), *TocFile);

		// SAME version validation as SIoStoreDependencyViewer (line 537)
		FIoStoreTocResource TocResource;
		FIoStatus TocStatus = FIoStoreTocResource::Read(*TocFile, EIoStoreTocReadOptions::Default, TocResource);

		if (!TocStatus.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to read TOC header from %s: %s"),
				*TocFile, *TocStatus.ToString());
			continue;
		}

		// SAME version check as SIoStoreDependencyViewer (lines 678-692)
		const uint8 TocVersion = TocResource.Header.Version;
		const uint8 LatestVersion = static_cast<uint8>(EIoStoreTocVersion::Latest);
		const uint8 InitialVersion = static_cast<uint8>(EIoStoreTocVersion::Initial);

		if (TocVersion > LatestVersion)
		{
			UE_LOG(LogIoStoreDependencyViewer, Error,
				TEXT("Incompatible IoStore version in %s: Container version %d > Latest supported %d"),
				*TocFile, TocVersion, LatestVersion);
			continue;
		}
		else if (TocVersion < InitialVersion)
		{
			UE_LOG(LogIoStoreDependencyViewer, Error,
				TEXT("Incompatible IoStore version in %s: Container version %d < Initial supported %d"),
				*TocFile, TocVersion, InitialVersion);
			continue;
		}

		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  TOC Version: %d (Latest: %d)"), TocVersion, LatestVersion);

		// SAME reader initialization (line 569)
		TUniquePtr<FIoStoreReader> Reader = MakeUnique<FIoStoreReader>();
		FString ContainerPath = FPaths::ChangeExtension(TocFile, TEXT(""));
		FIoStatus Status = Reader->Initialize(*ContainerPath, TMap<FGuid, FAES::FAESKey>());

		if (!Status.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to initialize reader for %s: %s"),
				*TocFile, *Status.ToString());
			continue;
		}

		int32 ChunkCount = Reader->GetChunkCount();
		TotalChunks += ChunkCount;
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Container loaded successfully: %d chunks"), ChunkCount);

		// SAME container header read that was crashing (line 633)
		FIoChunkId ContainerHeaderChunkId = CreateIoChunkId(Reader->GetContainerId().Value(), 0, EIoChunkType::ContainerHeader);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Attempting to read container header..."));

		TIoStatusOr<FIoBuffer> HeaderBuffer = Reader->Read(ContainerHeaderChunkId, FIoReadOptions());
		if (HeaderBuffer.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Container header read successfully: %llu bytes"), HeaderBuffer.ValueOrDie().GetSize());
		}
		else
		{
			UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("  Failed to read container header: %s"), *HeaderBuffer.Status().ToString());
		}
	}

	// Step 3: Load .uondemandtoc files (same as SIoStoreDependencyViewer::LoadOnDemandContainers)
	TArray<FString> OnDemandTocFiles;
	PlatformFile.FindFilesRecursively(OnDemandTocFiles, *DirectoryPath, TEXT(".uondemandtoc"));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .uondemandtoc files"), OnDemandTocFiles.Num());

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Test load completed: %d total chunks from %d containers"),
		TotalChunks, TocFiles.Num());

	return TotalChunks > 0;
}

void TestCloudDownloadSpecific(const FString& Namespace, const FString& Bucket, const FString& BuildId, const FString& DownloadPath)
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== Testing Cloud Download with Specific Build ==="));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Namespace: %s"), *Namespace);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Bucket: %s"), *Bucket);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Build ID: %s"), *BuildId);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Download Path: %s"), *DownloadPath);

	// Create a mock cloud build structure - same as used in SCloudDownloadDialog
	struct FTestCloudBuild
	{
		FString BuildName;
		FString BuildId;
		FString Changelist;
		FString BucketId;
		FString Namespace;
	};

	FTestCloudBuild Build;
	Build.BuildId = BuildId;
	Build.BucketId = Bucket;
	Build.Namespace = Namespace;
	Build.BuildName = TEXT("CommandlineTest");
	Build.Changelist = TEXT("Unknown");

	// Use the SAME download logic as SCloudDownloadDialog::DownloadBuild
	// Get zen.exe path - check for custom path in config first (SAME as SCloudDownloadDialog::LoadCloudSettings)
	FString ZenExePath;
	FString CustomZenPath;
	if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("ZenExePath"), CustomZenPath, GEngineIni))
	{
		ZenExePath = FPaths::ConvertRelativePathToFull(CustomZenPath);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Using custom zen.exe path from config: %s"), *ZenExePath);
	}
	else
	{
		// Default: relative to current executable
		FString ExeDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
		ZenExePath = FPaths::Combine(ExeDir, TEXT("zen.exe"));
	}
	FString OidcExePath = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPlatformProcess::BaseDir(), TEXT(".."), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe")));

	// Load proxy URL - SAME as SCloudDownloadDialog::LoadCloudSettings
	FString ProxyUrl;
	FString CloudSetting;
	if (GConfig && GConfig->GetString(TEXT("StorageServers"), TEXT("Cloud"), CloudSetting, GEngineIni))
	{
		int32 HostStartIdx = CloudSetting.Find(TEXT("Host=\""));
		if (HostStartIdx != INDEX_NONE)
		{
			HostStartIdx += 6;
			int32 HostEndIdx = CloudSetting.Find(TEXT("\""), ESearchCase::IgnoreCase, ESearchDir::FromStart, HostStartIdx);
			if (HostEndIdx != INDEX_NONE)
			{
				FString HostUrls = CloudSetting.Mid(HostStartIdx, HostEndIdx - HostStartIdx);
				TArray<FString> Urls;
				HostUrls.ParseIntoArray(Urls, TEXT(";"));
				if (Urls.Num() > 0)
				{
					ProxyUrl = Urls[0];
				}
			}
		}
	}
	if (ProxyUrl.IsEmpty())
	{
		ProxyUrl = TEXT("https://jupiter.devtools.epicgames.com");
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Settings:"));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  ZenExe: %s"), *ZenExePath);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  OidcExe: %s"), *OidcExePath);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Host: %s"), *ProxyUrl);

	if (!FPaths::FileExists(ZenExePath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("zen.exe not found at: %s"), *ZenExePath);
		return;
	}
	if (!FPaths::FileExists(OidcExePath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("OidcToken.exe not found at: %s"), *OidcExePath);
		return;
	}

	// Create download directory
	if (!IFileManager::Get().DirectoryExists(*DownloadPath))
	{
		if (!IFileManager::Get().MakeDirectory(*DownloadPath, true))
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to create download directory: %s (check permissions, disk space, or path validity)"), *DownloadPath);
			return;
		}
	}

	// EXACT SAME download command as SCloudDownloadDialog::DownloadBuild (line 606)
	// Added --verbose for progress visibility
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Starting download..."));
	FString Command = FString::Printf(
		TEXT("builds download --namespace=\"%s\" --bucket=\"%s\" --build-id=\"%s\" --local-path=\"%s\" --host \"%s\" --oidctoken-exe-path \"%s\" --wildcard=\"*.utoc;*.ucas;*.uondemandtoc;*.umeta\" --clean --enable-scavenge --verbose"),
		*EscapeCommandLineArgument(Build.Namespace),
		*EscapeCommandLineArgument(Build.BucketId),
		*EscapeCommandLineArgument(Build.BuildId),
		*EscapeCommandLineArgument(DownloadPath),
		*EscapeCommandLineArgument(ProxyUrl),
		*EscapeCommandLineArgument(OidcExePath)
	);

	FString Result;
	int32 ExitCode = RunZenCommand(ZenExePath, Command, Result);

	if (ExitCode != 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Download failed. Exit code: %d"), ExitCode);
		return;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Download completed successfully!"));

	// Find the actual directory containing .utoc files (may be in subdirectory)
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TArray<FString> TocFiles;
	PlatformFile.FindFilesRecursively(TocFiles, *DownloadPath, TEXT(".utoc"));

	if (TocFiles.Num() == 0)
	{
		// Try .uondemandtoc files
		TArray<FString> OnDemandTocFiles;
		PlatformFile.FindFilesRecursively(OnDemandTocFiles, *DownloadPath, TEXT(".uondemandtoc"));
		if (OnDemandTocFiles.Num() > 0)
		{
			TocFiles = OnDemandTocFiles;
		}
	}

	if (TocFiles.Num() == 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("No .utoc or .uondemandtoc files found in download directory: %s"), *DownloadPath);
		return;
	}

	// Get the directory of the first TOC file found
	FString ActualDir = FPaths::GetPath(TocFiles[0]);
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d TOC files in: %s"), TocFiles.Num(), *ActualDir);

	// Now load the directory using the SAME code path as the GUI
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading downloaded containers..."));

	if (!TestLoadFromDirectory(ActualDir))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to load containers from downloaded directory"));
		return;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== Test Completed Successfully ==="));
}

void TestTocToCSVFromCommandLine()
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== TOC to CSV Test ==="));

	// Parse command-line parameters
	FString Namespace, Bucket, BuildId;
	int32 MaxContainers = 5;

	if (!FParse::Value(FCommandLine::Get(), TEXT("namespace="), Namespace))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Missing required parameter: -namespace="));
		return;
	}

	if (!FParse::Value(FCommandLine::Get(), TEXT("bucket="), Bucket))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Missing required parameter: -bucket="));
		return;
	}

	if (!FParse::Value(FCommandLine::Get(), TEXT("build-id="), BuildId))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Missing required parameter: -build-id="));
		return;
	}

	FParse::Value(FCommandLine::Get(), TEXT("max-containers="), MaxContainers);

	// Setup paths
	FString TempDir = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("IoStoreDependencyViewer"), TEXT("TocCsvTest"));
	IFileManager::Get().MakeDirectory(*TempDir, true);

	// Download TOC files - check for custom zen.exe path in config first
	FString ZenExePath;
	FString CustomZenPath;
	if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("ZenExePath"), CustomZenPath, GEngineIni))
	{
		ZenExePath = FPaths::ConvertRelativePathToFull(CustomZenPath);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Using custom zen.exe path from config: %s"), *ZenExePath);
	}
	else
	{
		// Default: relative to current executable
		FString ExeDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
		ZenExePath = FPaths::Combine(ExeDir, TEXT("zen.exe"));
	}
	FString OidcExePath = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPlatformProcess::BaseDir(), TEXT(".."), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe")));

	// Load Engine.ini to get host URL from [StorageServers] Cloud setting
	FString ProxyUrl;
	// Read Cloud setting from [StorageServers] section
	FString CloudSetting;
	if (GConfig && GConfig->GetString(TEXT("StorageServers"), TEXT("Cloud"), CloudSetting, GEngineIni))
	{
		// Parse the Host= field from the Cloud setting
		int32 HostStartIdx = CloudSetting.Find(TEXT("Host=\""));
		if (HostStartIdx != INDEX_NONE)
		{
			HostStartIdx += 6; // Skip 'Host="'
			int32 HostEndIdx = CloudSetting.Find(TEXT("\""), ESearchCase::IgnoreCase, ESearchDir::FromStart, HostStartIdx);
			if (HostEndIdx != INDEX_NONE)
			{
				FString HostUrls = CloudSetting.Mid(HostStartIdx, HostEndIdx - HostStartIdx);
				// Split by semicolon and use first URL
				TArray<FString> Urls;
				HostUrls.ParseIntoArray(Urls, TEXT(";"));
				if (Urls.Num() > 0)
				{
					ProxyUrl = Urls[0];
				}
			}
		}
	}

	// Fallback to default if not found
	if (ProxyUrl.IsEmpty())
	{
		ProxyUrl = TEXT("https://jupiter.devtools.epicgames.com");
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Downloading TOC files..."));

	FString ZenCommand = FString::Printf(
		TEXT("builds download --namespace=\"%s\" --bucket=\"%s\" --build-id=\"%s\" --local-path=\"%s\" --wildcard=\"*.utoc;*.ucas\" --host \"%s\" --oidctoken-exe-path \"%s\""),
		*EscapeCommandLineArgument(Namespace), *EscapeCommandLineArgument(Bucket), *EscapeCommandLineArgument(BuildId),
		*EscapeCommandLineArgument(TempDir), *EscapeCommandLineArgument(ProxyUrl), *EscapeCommandLineArgument(OidcExePath));

	FString ZenOutput;
	int32 ZenResult = RunZenCommand(ZenExePath, ZenCommand, ZenOutput);

	if (ZenResult != 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Download failed"));
		return;
	}

	// Find TOC files
	TArray<FString> TocFiles;
	IFileManager::Get().FindFilesRecursive(TocFiles, *TempDir, TEXT("*.utoc"), true, false);

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d TOC files"), TocFiles.Num());

	// Create CSV
	FString CsvContent = TEXT("ContainerName,TocPath,TocSizeBytes,HasUcas,UcasSizeBytes\n");

	int64 TotalTocSize = 0;
	int64 TotalUcasSize = 0;
	int32 ProcessCount = FMath::Min(TocFiles.Num(), MaxContainers);

	for (int32 i = 0; i < ProcessCount; ++i)
	{
		FString TocPath = TocFiles[i];
		FString BaseName = FPaths::GetBaseFilename(TocPath);
		int64 TocSize = IFileManager::Get().FileSize(*TocPath);

		// Use FPaths::ChangeExtension instead of Replace to avoid path corruption
		// if the path contains ".utoc" in directory names
		FString UcasPath = FPaths::ChangeExtension(TocPath, TEXT(".ucas"));
		bool bHasUcas = FPaths::FileExists(UcasPath);
		int64 UcasSize = bHasUcas ? IFileManager::Get().FileSize(*UcasPath) : 0;

		CsvContent += FString::Printf(TEXT("%s,\"%s\",%lld,%s,%lld\n"),
			*BaseName, *TocPath, TocSize, bHasUcas ? TEXT("Yes") : TEXT("No"), UcasSize);

		TotalTocSize += TocSize;
		TotalUcasSize += UcasSize;
	}

	CsvContent += FString::Printf(TEXT("\nSUMMARY\n"));
	CsvContent += FString::Printf(TEXT("Containers,%d\n"), ProcessCount);
	CsvContent += FString::Printf(TEXT("Total TOC (MB),%.2f\n"), TotalTocSize / (1024.0 * 1024.0));
	CsvContent += FString::Printf(TEXT("Total UCAS (MB),%.2f\n"), TotalUcasSize / (1024.0 * 1024.0));

	FString CsvPath = FPaths::Combine(TempDir, TEXT("ContainerInfo.csv"));
	if (FFileHelper::SaveStringToFile(CsvContent, *CsvPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("\nSUCCESS! CSV created: %s"), *CsvPath);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Containers: %d"), ProcessCount);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Total TOC: %.2f MB"), TotalTocSize / (1024.0 * 1024.0));
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Total UCAS: %.2f MB"), TotalUcasSize / (1024.0 * 1024.0));
	}
	else
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to write CSV"));
	}
}
