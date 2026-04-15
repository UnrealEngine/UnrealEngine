// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreDependencyViewer.h"
#include "SIoStoreDependencyViewer.h"
#include "RequiredProgramMainCPPInclude.h"
#include "StandaloneRenderer.h"
#include "Framework/Application/SlateApplication.h"
#include "FIoStoreScript.h"
#include "FIoStoreScriptRunner.h"
#include "IoStoreZenQuery.h"
#include "IoStoreConfigHelpers.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/FileHelper.h"

DEFINE_LOG_CATEGORY(LogIoStoreDependencyViewer);

IMPLEMENT_APPLICATION(IoStoreDependencyViewer, "IoStoreDependencyViewer");

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	// Initialize core
	int32 PreInitResult = GEngineLoop.PreInit(ArgC, ArgV);
	if (PreInitResult != 0)
	{
		// PreInit failed - abort before using subsystems that assume successful initialization
		return PreInitResult;
	}

	// Track exit code for test modes
	int32 ExitCode = 0;
	bool bRunGuiMode = true;

	// Show help if requested
	if (FParse::Param(FCommandLine::Get(), TEXT("help")) || FParse::Param(FCommandLine::Get(), TEXT("h")) || FParse::Param(FCommandLine::Get(), TEXT("?")))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "IoStore Dependency Viewer");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "========================");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "GUI Mode (default):");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe [-Path=<directory>]");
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
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ListBuilds -namespace=<ns> [-bucket=<name>] [-filter=<pattern>] [-output=<file>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Queries available cloud builds and outputs JSON.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    -bucket=<name>  Query only this bucket (skips namespace enumeration, much faster)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - Export Assets:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ExportAssets -output=<file> <source>");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Exports all assets and metadata to JSON.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "CLI - Export Dependencies:");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  IoStoreDependencyViewer.exe -ExportDeps -output=<file> <source> [-root=<package>] [-depth=<n>]");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    Exports dependency graph to JSON. Without -root, exports full flat table.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    With -root, exports BFS subgraph from that package to -depth.");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Source options (for -ExportAssets and -ExportDeps):");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -ini=<download.ini>    Load from a previously downloaded cloud build");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -path=<directory>      Load from a local directory with .utoc files");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  -namespace=<ns> -bucket=<bucket> -BuildId=<id>  Download from cloud then export");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    [-DownloadPath=<dir>]  Where to download (default: CookedBuild/CLIDownload)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "    [-partial]             Use partial/metadata-only download");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "");

		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
		return 0;
	}

	// Parse command line for initial path, test mode, and script
	FString InitialPath;
	FParse::Value(FCommandLine::Get(), TEXT("Path="), InitialPath);

	FString ScriptPath;
	FParse::Value(FCommandLine::Get(), TEXT("Script="), ScriptPath);

	// Check for test mode
	if (FParse::Param(FCommandLine::Get(), TEXT("TestOnDemandToc")))
	{
		FString TestPath = InitialPath.IsEmpty() ? TEXT("D:\\Fortnite4\\CookedBuild\\WindowsClient\\FortniteGame\\Content\\Paks") : InitialPath;
		TestOnDemandTocLoading(TestPath);
		// Note: Test function logs results; assume success if it returns without crashing
		ExitCode = 0;
		bRunGuiMode = false;
	}
	// Check for cloud download test mode
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestCloudDownload")))
	{
		FString DownloadPath = InitialPath.IsEmpty() ? FPaths::Combine(FPaths::ProjectDir(), TEXT("CookedBuild/IoStoreDependencyViewer/TestDownload")) : InitialPath;
		TestCloudDownload(DownloadPath);
		// Note: Test function logs results; assume success if it returns without crashing
		ExitCode = 0;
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
			UE_LOGF(LogIoStoreDependencyViewer, Error, "Example: -DownloadBuild -namespace=fortnite.oplog -bucket=fortnitegame.staged-build.fortnite-dev-fn-40.windows-client -BuildId=09ad702765a4b9f4cbd7c521");
			ExitCode = 1;
		}
		else
		{
			if (DownloadPath.IsEmpty())
			{
				DownloadPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("CookedBuild/IoStoreDependencyViewer/TestDownload"));
			}
			TestCloudDownloadSpecific(Namespace, Bucket, BuildId, DownloadPath);
			// Note: Test function logs results; assume success if it returns without crashing
			ExitCode = 0;
		}
		bRunGuiMode = false;
	}
	// Check for TOC to CSV test mode
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestTocToCSV")))
	{
		TestTocToCSVFromCommandLine();
		// Note: Test function logs results; assume success if it returns without crashing
		ExitCode = 0;
		bRunGuiMode = false;
	}
	// Check for baseline UCAS reading test
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestBaselineUcas")))
	{
		bool bSuccess = RunTestBaselineUcas();
		ExitCode = bSuccess ? 0 : 1;
		bRunGuiMode = false;
	}
	// Check for cloud partial download UCAS reading test
	else if (FParse::Param(FCommandLine::Get(), TEXT("TestCloudPartialDownloadUCas")))
	{
		bool bSuccess = RunTestCloudPartialDownloadUCas();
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
		TestPartialDownload();
		ExitCode = 0;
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
		FParse::Value(FCommandLine::Get(), TEXT("namespace="), Namespace);
		FParse::Value(FCommandLine::Get(), TEXT("filter="), Filter);
		FParse::Value(FCommandLine::Get(), TEXT("output="), OutputFile);
		FParse::Value(FCommandLine::Get(), TEXT("bucket="), BucketFilter);

		if (Namespace.IsEmpty())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "-ListBuilds requires -namespace=<ns>");
			ExitCode = 1;
		}
		else
		{
			// Resolve zen/oidc paths and proxy URL
			FString LZenExePath, LOidcExePath, LProxyUrl;
			IoStoreConfig::FindZenExePath(LZenExePath);
			IoStoreConfig::FindOidcTokenExePath(LOidcExePath, LZenExePath);
			LProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();

			TArray<FString> Buckets;

			if (!BucketFilter.IsEmpty())
			{
				// User specified a specific bucket - skip the expensive namespace query entirely
				Buckets.Add(BucketFilter);
				UE_LOGF(LogIoStoreDependencyViewer, Display, "Using specified bucket: %ls", *BucketFilter);
			}
			else
			{
				// Query namespaces to get buckets
				TArray<IoStoreZenQuery::FCloudNamespace> Namespaces;
				FString ErrorMsg;
				if (!IoStoreZenQuery::QueryNamespaces(LZenExePath, LOidcExePath, LProxyUrl, Namespaces, ErrorMsg))
				{
					UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to query namespaces: %ls", *ErrorMsg);
					ExitCode = 1;
				}
				else
				{
					// Find matching namespace and get its buckets
					for (const auto& NS : Namespaces)
					{
						if (NS.Name == Namespace)
						{
							Buckets = NS.Buckets;
							break;
						}
					}
				}
			}

			if (ExitCode == 0)
			{
				if (Buckets.Num() == 0)
				{
					UE_LOGF(LogIoStoreDependencyViewer, Error, "Namespace '%ls' not found or has no buckets", *Namespace);
					ExitCode = 1;
				}
				else
				{
					FString ErrorMsg;
					TArray<IoStoreZenQuery::FCloudBuild> Builds;
					if (!IoStoreZenQuery::QueryBuilds(LZenExePath, LOidcExePath, LProxyUrl, Namespace, Buckets, Builds, ErrorMsg))
					{
						UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to query builds: %ls", *ErrorMsg);
						ExitCode = 1;
					}
					else
					{
						// Apply filter if provided
						if (!Filter.IsEmpty())
						{
							Builds.RemoveAll([&Filter](const IoStoreZenQuery::FCloudBuild& B) {
								return !B.BuildName.Contains(Filter);
							});
						}

						// Build JSON
						TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
						TArray<TSharedPtr<FJsonValue>> BuildArray;
						for (const auto& Build : Builds)
						{
							BuildArray.Add(MakeShared<FJsonValueObject>(IoStoreZenQuery::BuildToJsonObject(Build)));
						}
						RootObj->SetArrayField(TEXT("builds"), BuildArray);

						FString JsonString;
						TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
						FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
						Writer->Close();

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
			}
		}
		bRunGuiMode = false;
	}
	// CLI: Export assets or dependencies (shared setup)
	else if (FParse::Param(FCommandLine::Get(), TEXT("ExportAssets")) ||
			 FParse::Param(FCommandLine::Get(), TEXT("ExportDeps")))
	{
		bool bExportAssets = FParse::Param(FCommandLine::Get(), TEXT("ExportAssets"));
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
			if (bCloudDownload && IniPath.IsEmpty() && DirPath.IsEmpty())
			{
				if (CloudDownloadPath.IsEmpty())
				{
					CloudDownloadPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("CookedBuild/IoStoreDependencyViewer/CLIDownload"));
				}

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
					FString DownloadIniPath = FPaths::Combine(CloudDownloadPath, TEXT("download.ini"));
					FConfigFile DownloadConfig;
					DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BuildName"), *FString::Printf(TEXT("CLI-%s"), *CloudBuildId));
					DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BuildId"), *CloudBuildId);
					DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Namespace"), *CloudNamespace);
					DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BucketId"), *CloudBucket);
					DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Host"), IoStoreZenQuery::GetDefaultProxyUrl());
					DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("PartialDownloadsEnabled"), bPartial ? TEXT("true") : TEXT("false"));

					// Scan download directory for platform subdirectories
					TArray<FString> PlatformDirs;
					IFileManager::Get().IterateDirectory(*CloudDownloadPath, [&PlatformDirs](const TCHAR* Path, bool bIsDirectory) -> bool
					{
						if (bIsDirectory)
						{
							FString DirName = FPaths::GetCleanFilename(Path);
							if (!DirName.StartsWith(TEXT(".")) && !DirName.Equals(TEXT("PartCache")) && !DirName.Equals(TEXT("FortniteGame")))
							{
								FString MetadataPath = FPaths::Combine(Path, TEXT("Metadata"));
								if (IFileManager::Get().DirectoryExists(*MetadataPath))
								{
									PlatformDirs.Add(DirName);
								}
							}
						}
						return true;
					});
					if (PlatformDirs.Num() > 0)
					{
						DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Platforms"), *FString::Join(PlatformDirs, TEXT(", ")));
					}

					DownloadConfig.Write(DownloadIniPath);

					// Use download.ini path so LoadCloudBuild handles crypto keys
					IniPath = DownloadIniPath;
				}
			}

			if (ExitCode == 0)
			{
				// Init Slate for progress dialog during loading
				FSlateApplication::InitializeAsStandaloneApplication(GetStandardStandaloneRenderer());

				TSharedPtr<SIoStoreDependencyViewer> Viewer = SNew(SIoStoreDependencyViewer);
				Viewer->bIsRunningScript = true;

				bool bLoaded = false;
				if (!IniPath.IsEmpty())
				{
					// Load from download.ini
					IoStoreConfig::FCloudBuildConfig Config;
					if (IoStoreConfig::ParseDownloadIni(IniPath, Config))
					{
						bLoaded = Viewer->LoadCloudBuild(Config);
					}
				}
				else if (bCloudDownload)
				{
					// Load with cloud build parameters from CLI args
					IoStoreConfig::FCloudBuildConfig Config;
					Config.Namespace = CloudNamespace;
					Config.BucketId = CloudBucket;
					Config.BuildId = CloudBuildId;
					Config.Host = IoStoreZenQuery::GetDefaultProxyUrl();
					Config.DownloadDirectory = DirPath;
					Config.bPartialDownload = bPartial;
					bLoaded = Viewer->LoadCloudBuild(Config);
				}
				else
				{
					bLoaded = Viewer->LoadFromDirectory(DirPath);
				}

				if (bLoaded)
				{
					bool bExported = false;
					if (bExportAssets)
					{
						bExported = Viewer->ExportAssetsToJson(OutputFile);
					}
					else
					{
						bExported = Viewer->ExportDepsToJson(OutputFile, RootPackage, Depth);
					}
					ExitCode = bExported ? 0 : 1;
				}
				else
				{
					UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to load data");
					ExitCode = 1;
				}

				// Cleanup
				Viewer.Reset();
			}
		}
		bRunGuiMode = false;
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

		// CRITICAL: Destroy widgets BEFORE Slate shutdown to prevent ICU crash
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

		// Shutdown Slate
		FSlateApplication::Shutdown();
	}

	// Ensure Slate is shut down if it was initialized (CLI modes init Slate but skip the GUI block)
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Shutdown();
	}

	// Clean exit - ensure proper shutdown sequence for GUI and test modes
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Exiting with code: %d", ExitCode);
	FEngineLoop::AppPreExit();
	FModuleManager::Get().UnloadModulesAtShutdown();
	FEngineLoop::AppExit();

	return ExitCode;
}
