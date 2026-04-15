// Copyright Epic Games, Inc. All Rights Reserved.

#include "FIoStoreScriptRunner.h"
#include "SIoStoreDependencyViewer.h"
#include "IoStoreZenQuery.h"
#include "IoStoreConfigHelpers.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "Misc/FileHelper.h"
#include "Misc/ConfigCacheIni.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"

FIoStoreScriptRunner::FIoStoreScriptRunner(TSharedPtr<SIoStoreDependencyViewer> InViewer,
	TSharedPtr<SWindow> InWindow,
	const FIoStoreScript& InScript)
	: Viewer(InViewer), Window(InWindow), Script(InScript)
{
	// Resolve zen and oidc paths
	ZenExePath = FString();
	OidcExePath = FString();

	IoStoreConfig::FindZenExePath(ZenExePath);
	IoStoreConfig::FindOidcTokenExePath(OidcExePath, ZenExePath);

	// Enable script mode so the viewer skips user prompts (e.g. progress OK button)
	if (Viewer.IsValid())
	{
		Viewer->bIsRunningScript = true;
	}

	UE_LOGF(LogTemp, Display, "IoStoreScriptRunner created with %d steps", Script.Steps.Num());
}

FIoStoreScriptRunner::~FIoStoreScriptRunner()
{
	if (Viewer.IsValid())
	{
		Viewer->bIsRunningScript = false;
	}
}

void FIoStoreScriptRunner::RequestCancel()
{
	UE_LOGF(LogTemp, Warning, "Script execution cancelled by user");
	bCancelRequested = true;
}

bool FIoStoreScriptRunner::Tick(float DeltaTime)
{
	if (bIsFinished || !Viewer.IsValid())
	{
		return false;
	}

	if (bCancelRequested)
	{
		ExitCode = 2;  // Distinct from error (1) and success (0)
		bIsFinished = true;
		return false;
	}

	// Handle wait state
	if (bWaiting)
	{
		WaitRemaining -= DeltaTime;
		if (WaitRemaining <= 0.0f)
		{
			bWaiting = false;
			UE_LOGF(LogTemp, Display, "Wait completed, continuing script");
		}
		else
		{
			return true;
		}
	}

	// Execute current step
	if (CurrentStep < Script.Steps.Num())
	{
		const FIoStoreScriptStep& Step = Script.Steps[CurrentStep];
		FString ErrorMessage;

		UE_LOGF(LogTemp, Display, "Executing script step %d/%d", CurrentStep + 1, Script.Steps.Num());

		if (!ExecuteStep(Step, ErrorMessage))
		{
			ShowErrorAndExit(ErrorMessage);
			return false;
		}

		CurrentStep++;
		return true;
	}

	// All steps completed
	UE_LOGF(LogTemp, Display, "Script completed successfully");
	bIsFinished = true;
	ExitCode = 0;

	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}

	return false;  // Stop ticking
}

bool FIoStoreScriptRunner::ExecuteStep(const FIoStoreScriptStep& Step, FString& OutError)
{
	switch (Step.Action)
	{
		case EIoStoreScriptAction::LoadCloudBuild:
		{
			// Required params: namespace, bucket, buildId, downloadPath
			// Optional params: buildName, changelist, platforms (needed for crypto.json resolution)
			FString Namespace = Step.Params.FindRef(TEXT("namespace"));
			FString Bucket = Step.Params.FindRef(TEXT("bucket"));
			FString BuildId = Step.Params.FindRef(TEXT("buildId"));
			FString DownloadPath = Step.Params.FindRef(TEXT("downloadPath"));
			FString BuildName = Step.Params.FindRef(TEXT("buildName"));
			FString Changelist = Step.Params.FindRef(TEXT("changelist"));
			FString Platforms = Step.Params.FindRef(TEXT("platforms"));
			bool bPartial = Step.Params.FindRef(TEXT("partial")) == TEXT("true");

			if (Namespace.IsEmpty() || Bucket.IsEmpty() || BuildId.IsEmpty() || DownloadPath.IsEmpty())
			{
				OutError = TEXT("LoadCloudBuild requires: namespace, bucket, buildId, downloadPath");
				return false;
			}

			// Download the build
			FString EffectiveBuildName = BuildName.IsEmpty() ? FString::Printf(TEXT("Script-%s"), *BuildId) : BuildName;
			// Try to extract changelist from build name if not provided explicitly
			FString EffectiveChangelist = Changelist;
			if (EffectiveChangelist.IsEmpty())
			{
				EffectiveChangelist = IoStoreConfig::ParseChangelistFromBuildName(EffectiveBuildName);
			}

			IoStoreZenQuery::FCloudBuild Build(EffectiveBuildName, BuildId, EffectiveChangelist, Bucket, Namespace, FDateTime::Now());
			FString ProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();

			FString ErrorMsg;
			if (!IoStoreZenQuery::DownloadBuild(ZenExePath, OidcExePath, ProxyUrl, Build, DownloadPath, bPartial, ErrorMsg))
			{
				OutError = FString::Printf(TEXT("Failed to download build: %s"), *ErrorMsg);
				return false;
			}

			// Write download.ini so LoadCloudBuild can find crypto.json via template vars
			FString DownloadIniPath = FPaths::Combine(DownloadPath, TEXT("download.ini"));
			FConfigFile DownloadConfig;
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BuildName"), *EffectiveBuildName);
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BuildId"), *BuildId);
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Changelist"), *EffectiveChangelist);
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Namespace"), *Namespace);
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("BucketId"), *Bucket);
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Host"), *ProxyUrl);
			DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("PartialDownloadsEnabled"), bPartial ? TEXT("true") : TEXT("false"));

			// Use platforms from script params, or scan downloaded directory structure
			if (!Platforms.IsEmpty())
			{
				DownloadConfig.SetString(TEXT("CloudBuild"), TEXT("Platforms"), *Platforms);
			}
			else
			{
				TArray<FString> PlatformDirs;
				IFileManager::Get().IterateDirectory(*DownloadPath, [&PlatformDirs](const TCHAR* Path, bool bIsDirectory) -> bool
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
			}

			DownloadConfig.Write(DownloadIniPath);

			// Load via download.ini which handles crypto.json resolution
			IoStoreConfig::FCloudBuildConfig Config;
			if (!IoStoreConfig::ParseDownloadIni(DownloadIniPath, Config))
			{
				OutError = TEXT("Failed to parse generated download.ini");
				return false;
			}

			if (!Viewer->LoadCloudBuild(Config))
			{
				OutError = TEXT("Failed to load build from directory");
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::LoadCloudBuildIni:
		{
			FString IniPath = Step.Params.FindRef(TEXT("path"));
			if (IniPath.IsEmpty())
			{
				OutError = TEXT("LoadCloudBuildIni requires: path (to download.ini)");
				return false;
			}

			IoStoreConfig::FCloudBuildConfig Config;
			if (!IoStoreConfig::ParseDownloadIni(IniPath, Config))
			{
				OutError = FString::Printf(TEXT("Failed to parse download.ini: %s"), *IniPath);
				return false;
			}

			if (!Viewer->LoadCloudBuild(Config))
			{
				OutError = FString::Printf(TEXT("Failed to load cloud build from: %s"), *IniPath);
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::LoadDirectory:
		{
			FString DirectoryPath = Step.Params.FindRef(TEXT("path"));
			if (DirectoryPath.IsEmpty())
			{
				OutError = TEXT("LoadDirectory requires: path");
				return false;
			}

			Viewer->ClearAllData();
			if (!Viewer->LoadFromDirectory(DirectoryPath))
			{
				OutError = TEXT("Failed to load directory");
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::ListBuilds:
		{
			FString Namespace = Step.Params.FindRef(TEXT("namespace"));
			FString Filter = Step.Params.FindRef(TEXT("filter"));
			FString OutputPath = Step.Params.FindRef(TEXT("output"));

			if (Namespace.IsEmpty() || OutputPath.IsEmpty())
			{
				OutError = TEXT("ListBuilds requires: namespace, output");
				return false;
			}

			// Get proxy URL and query buckets for namespace
			FString ProxyUrl = IoStoreZenQuery::GetDefaultProxyUrl();
			FString Bucket = Step.Params.FindRef(TEXT("bucket"));

			TArray<FString> BucketsToQuery;
			FString ErrorMsg;

			if (!Bucket.IsEmpty())
			{
				BucketsToQuery.Add(Bucket);
			}
			else
			{
				// Query namespaces to find all buckets
				TArray<IoStoreZenQuery::FCloudNamespace> Namespaces;
				if (!IoStoreZenQuery::QueryNamespaces(ZenExePath, OidcExePath, ProxyUrl, Namespaces, ErrorMsg))
				{
					OutError = FString::Printf(TEXT("Failed to query namespaces: %s"), *ErrorMsg);
					return false;
				}
				for (const auto& NS : Namespaces)
				{
					if (NS.Name == Namespace)
					{
						BucketsToQuery = NS.Buckets;
						break;
					}
				}
				if (BucketsToQuery.Num() == 0)
				{
					OutError = FString::Printf(TEXT("Namespace '%s' not found or has no buckets"), *Namespace);
					return false;
				}
			}

			TArray<IoStoreZenQuery::FCloudBuild> Builds;
			if (!IoStoreZenQuery::QueryBuilds(ZenExePath, OidcExePath, ProxyUrl, Namespace, BucketsToQuery, Builds, ErrorMsg))
			{
				OutError = FString::Printf(TEXT("Failed to query builds: %s"), *ErrorMsg);
				return false;
			}

			// Write to JSON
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

			if (!FFileHelper::SaveStringToFile(JsonString, *OutputPath))
			{
				OutError = FString::Printf(TEXT("Failed to write builds JSON to: %s"), *OutputPath);
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::Wait:
		{
			FString SecondsStr = Step.Params.FindRef(TEXT("seconds"));
			if (SecondsStr.IsEmpty())
			{
				OutError = TEXT("Wait requires: seconds");
				return false;
			}

			WaitRemaining = FCString::Atof(*SecondsStr);
			bWaiting = true;
			UE_LOGF(LogTemp, Display, "Waiting for %.1f seconds", WaitRemaining);
			return true;
		}

		case EIoStoreScriptAction::ExportAssets:
		{
			FString OutputPath = Step.Params.FindRef(TEXT("output"));
			if (OutputPath.IsEmpty())
			{
				OutError = TEXT("ExportAssets requires: output");
				return false;
			}

			if (!Viewer->ExportAssetsToJson(OutputPath))
			{
				OutError = TEXT("Failed to export assets");
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::ExportDeps:
		{
			FString OutputPath = Step.Params.FindRef(TEXT("output"));
			FString RootPackage = Step.Params.FindRef(TEXT("root"));
			int32 Depth = -1;

			if (OutputPath.IsEmpty())
			{
				OutError = TEXT("ExportDeps requires: output");
				return false;
			}

			FString DepthStr = Step.Params.FindRef(TEXT("depth"));
			if (!DepthStr.IsEmpty())
			{
				Depth = FCString::Atoi(*DepthStr);
			}

			if (!Viewer->ExportDepsToJson(OutputPath, RootPackage, Depth))
			{
				OutError = TEXT("Failed to export dependencies");
				return false;
			}

			return true;
		}

		case EIoStoreScriptAction::SelectAsset:
		{
			FString AssetName = Step.Params.FindRef(TEXT("name"));
			if (AssetName.IsEmpty())
			{
				OutError = TEXT("SelectAsset requires: name");
				return false;
			}

			Viewer->SelectAsset(AssetName);
			return true;
		}

		case EIoStoreScriptAction::Quit:
		{
			UE_LOGF(LogTemp, Display, "Script reached Quit action");
			bIsFinished = true;
			ExitCode = 0;
			if (Window.IsValid())
			{
				Window->RequestDestroyWindow();
			}
			return true;
		}

		default:
		{
			OutError = TEXT("Unknown action");
			return false;
		}
	}
}

void FIoStoreScriptRunner::ShowErrorAndExit(const FString& ErrorMessage)
{
	UE_LOGF(LogTemp, Error, "Script execution failed: %ls", *ErrorMessage);

	bIsFinished = true;
	ExitCode = 1;

	// Only show modal dialog if we have a visible window (GUI mode)
	// In headless/CLI mode, just log the error and exit
	if (Window.IsValid())
	{
		FText ErrorText = FText::FromString(FString::Printf(TEXT("Script execution failed:\n\n%s"), *ErrorMessage));
		FMessageDialog::Open(EAppMsgType::Ok, ErrorText, FText::FromString(TEXT("Error")));
		Window->RequestDestroyWindow();
	}
}
