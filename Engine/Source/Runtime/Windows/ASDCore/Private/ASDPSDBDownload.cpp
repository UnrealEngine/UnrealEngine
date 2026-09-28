// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDPSDBDownload.h"
#include "ASDPSDBManifest.h"
#include "ASDPSDBRegistration.h"
#include "ASDJsonUtils.h"

#include "ASDCoreLog.h"
#include "ASDCompression.h"
#include "ASDUtils.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeBool.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace ASDCore
{
	constexpr double RequestTimeoutSeconds = 60.0;
	constexpr float RequestPollSeconds = 0.01f;
	constexpr int32 ASDInstalledPSDBVersion = 1;

	struct FASDInstalledPSDB
	{
		FString ApplicationId;
		FString AdapterFamily;
		uint64 ABI = 0;
		FIoHash PSDBId;
		FString InstalledFile;
	};

	static bool WriteASDInstalledPSDB(const FString& FilePath, const FASDInstalledPSDB& Record, FString& OutError)
	{
		FString Json;
		TSharedRef<FASDJsonWriter> Writer = FASDJsonWriterFactory::Create(&Json);

		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("schemaVersion"), ASDInstalledPSDBVersion);
		Writer->WriteValue(TEXT("applicationId"), Record.ApplicationId);
		Writer->WriteValue(TEXT("adapterFamily"), Record.AdapterFamily);
		Writer->WriteValue(TEXT("abi"), LexToString(Record.ABI));
		WriteHashField(Writer, TEXT("psdbId"), Record.PSDBId);
		Writer->WriteValue(TEXT("installedFile"), Record.InstalledFile);
		Writer->WriteObjectEnd();
		Writer->Close();

		return SaveJsonToFile(FilePath, Json, OutError);
	}

	static bool ReadASDInstalledPSDB(const FString& FilePath, FASDInstalledPSDB& OutRecord, FString& OutError)
	{
		OutRecord = FASDInstalledPSDB();

		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *FilePath))
		{
			OutError = FString::Printf(TEXT("Could not read '%s'"), *FilePath);
			return false;
		}

		TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(Json);
		TSharedPtr<FJsonObject> RootObject;
		if (!FJsonSerializer::Deserialize(JsonReader, RootObject) || !RootObject.IsValid())
		{
			OutError = FString::Printf(TEXT("Could not parse '%s'"), *FilePath);
			return false;
		}

		int32 SchemaVersion = 0;
		if (!RootObject->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != ASDInstalledPSDBVersion ||
			!RootObject->TryGetStringField(TEXT("applicationId"), OutRecord.ApplicationId) ||
			!RootObject->TryGetStringField(TEXT("adapterFamily"), OutRecord.AdapterFamily) ||
			!RootObject->TryGetStringField(TEXT("installedFile"), OutRecord.InstalledFile) ||
			!ReadDecimalStringField(RootObject, TEXT("abi"), OutRecord.ABI))
		{
			OutError = FString::Printf(TEXT("Missing or invalid fields in '%s'"), *FilePath);
			return false;
		}

		OutRecord.PSDBId = ReadHashField(RootObject, TEXT("psdbId"));
		if (OutRecord.PSDBId.IsZero())
		{
			OutError = FString::Printf(TEXT("Missing or invalid psdbId in '%s'"), *FilePath);
			return false;
		}
		return true;
	}

	struct FHttpRequestState
	{
		FThreadSafeBool bCompleted = false;
		bool bSucceeded = false;
		int32 ResponseCode = 0;
		TArray<uint8> Data;
		FString Error;
	};

	bool DownloadUrlBlocking(const FString& Url, TArray<uint8>& OutData, FString& OutError, double TimeoutSeconds, int32* OutResponseCode)
	{
		if (OutResponseCode != nullptr)
		{
			*OutResponseCode = 0;
		}
		if (TimeoutSeconds <= 0.0)
		{
			TimeoutSeconds = RequestTimeoutSeconds;
		}

		FHttpModule& HttpModule = FModuleManager::LoadModuleChecked<FHttpModule>(TEXT("HTTP"));
		FHttpRequestRef Request = HttpModule.CreateRequest();
		Request->SetURL(Url);
		Request->SetVerb(TEXT("GET"));

		TSharedRef<FHttpRequestState, ESPMode::ThreadSafe> State = MakeShared<FHttpRequestState, ESPMode::ThreadSafe>();

		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
		Request->OnProcessRequestComplete().BindLambda(
			[State](FHttpRequestPtr, FHttpResponsePtr Response, bool bWasSuccessful)
			{
				State->ResponseCode = Response.IsValid() ? Response->GetResponseCode() : 0;
				State->bSucceeded = bWasSuccessful && Response.IsValid() && EHttpResponseCodes::IsOk(State->ResponseCode);
				if (State->bSucceeded)
				{
					State->Data = Response->GetContent();
				}
				else if (Response.IsValid())
				{
					State->Error = FString::Printf(TEXT("HTTP request failed with status %d"), Response->GetResponseCode());
				}
				else
				{
					State->Error = TEXT("HTTP request failed without a response");
				}
				State->bCompleted = true;
			});

		if (!Request->ProcessRequest())
		{
			OutError = TEXT("Could not start HTTP request");
			return false;
		}

		const double StartSeconds = FPlatformTime::Seconds();
		while (!State->bCompleted)
		{
			if (FPlatformTime::Seconds() - StartSeconds >= TimeoutSeconds)
			{
				Request->CancelRequest();
				OutError = FString::Printf(TEXT("HTTP request timed out after %.1f seconds"), TimeoutSeconds);
				return false;
			}
			FPlatformProcess::Sleep(RequestPollSeconds);
		}

		if (OutResponseCode != nullptr)
		{
			*OutResponseCode = State->ResponseCode;
		}
		if (!State->bSucceeded)
		{
			OutError = State->Error;
			return false;
		}

		OutData = MoveTemp(State->Data);
		return true;
	}

	bool ReplaceFileWithBackup(
		const FString& DestinationPath,
		const FString& SourcePath,
		FString& OutError)
	{
		// MoveFile cannot replace an existing destination, so the old file is moved aside as .bak
		// and restored if the install fails. A crash between those two steps leaves the backup;
		// the next boot re-downloads.
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const FString BackupPath = DestinationPath + TEXT(".bak");
		PlatformFile.DeleteFile(*BackupPath);
		const bool bHadDestination = PlatformFile.FileExists(*DestinationPath);

		if (bHadDestination && !PlatformFile.MoveFile(*BackupPath, *DestinationPath))
		{
			PlatformFile.DeleteFile(*SourcePath);
			OutError = FString::Printf(TEXT("Could not back up installed PSDB '%s'"), *DestinationPath);
			return false;
		}

		if (!PlatformFile.MoveFile(*DestinationPath, *SourcePath))
		{
			PlatformFile.DeleteFile(*SourcePath);
			if (bHadDestination && !PlatformFile.MoveFile(*DestinationPath, *BackupPath))
			{
				UE_LOGF(LogASDCore, Error, "Could not restore installed PSDB backup '%ls'", *BackupPath);
				OutError = FString::Printf(TEXT("Could not install PSDB '%s' or restore its backup"), *DestinationPath);
				return false;
			}

			OutError = FString::Printf(TEXT("Could not install PSDB '%s'"), *DestinationPath);
			return false;
		}

		if (bHadDestination)
		{
			PlatformFile.DeleteFile(*BackupPath);
		}
		return true;
	}

bool ResolvePSDBDownloadPlan(
	TConstArrayView<uint8> ManifestData,
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory,
	FASDPSDBDownloadPlan& OutPlan,
	FString& OutError)
{
	OutPlan = FASDPSDBDownloadPlan();
	OutError.Reset();
	if (!ParseASDPSDBManifest(ManifestData, OutPlan.Manifest, OutError))
	{
		return false;
	}
	if (OutPlan.Manifest.Identity.AppName != ExpectedIdentity.AppName ||
		OutPlan.Manifest.Identity.EngineName != ExpectedIdentity.EngineName ||
		OutPlan.Manifest.Identity.EngineVersion != ExpectedIdentity.EngineVersion)
	{
		OutError = TEXT("PSDB manifest application identity does not match the running application");
		return false;
	}

	const FString SanitizedAdapterFamily = SanitizeAdapterFamilyName(LocalAdapter.AdapterFamily);
	TMap<FString, int32> BestEntryByFilename;
	for (int32 EntryIndex = 0; EntryIndex < OutPlan.Manifest.Files.Num(); ++EntryIndex)
	{
		const FASDPSDBManifestEntry& Entry = OutPlan.Manifest.Files[EntryIndex];
		if (SanitizeAdapterFamilyName(Entry.AdapterFamily) != SanitizedAdapterFamily ||
			Entry.ABI < LocalAdapter.MinABIVersion || Entry.ABI > LocalAdapter.MaxABIVersion)
		{
			continue;
		}
		const FString Filename = FPaths::GetCleanFilename(Entry.Path);
		int32* ExistingIndex = BestEntryByFilename.Find(Filename);
		if (ExistingIndex == nullptr || Entry.ABI > OutPlan.Manifest.Files[*ExistingIndex].ABI)
		{
			BestEntryByFilename.Add(Filename, EntryIndex);
		}
	}
	if (BestEntryByFilename.IsEmpty())
	{
		OutError = FString::Printf(TEXT("No PSDB matches adapter '%s' (sanitized '%s'), ABI range [%llu, %llu]"),
			*LocalAdapter.AdapterFamily, *SanitizedAdapterFamily,
			static_cast<unsigned long long>(LocalAdapter.MinABIVersion),
			static_cast<unsigned long long>(LocalAdapter.MaxABIVersion));
		return false;
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.CreateDirectoryTree(*DestinationDirectory))
	{
		OutError = FString::Printf(TEXT("Could not create PSDB directory '%ls'"), *DestinationDirectory);
		return false;
	}
	OutPlan.DestinationDirectory = DestinationDirectory;
	OutPlan.SelectedAdapterFamily = LocalAdapter.AdapterFamily;

	FString BaseUrl = ManifestUrl;
	int32 QueryIndex = INDEX_NONE;
	if (BaseUrl.FindChar(TEXT('?'), QueryIndex))
	{
		BaseUrl.LeftInline(QueryIndex);
	}
	int32 FragmentIndex = INDEX_NONE;
	if (BaseUrl.FindChar(TEXT('#'), FragmentIndex))
	{
		BaseUrl.LeftInline(FragmentIndex);
	}
	int32 SlashIndex = INDEX_NONE;
	if (!BaseUrl.FindLastChar(TEXT('/'), SlashIndex))
	{
		OutError = TEXT("PSDB manifest URL has no path separator");
		return false;
	}
	BaseUrl = BaseUrl.Left(SlashIndex + 1);

	TArray<FString> SortedFilenames;
	BestEntryByFilename.GetKeys(SortedFilenames);
	SortedFilenames.Sort();
	for (const FString& Filename : SortedFilenames)
	{
		const FASDPSDBManifestEntry& Entry = OutPlan.Manifest.Files[BestEntryByFilename[Filename]];
		FASDPSDBDownloadArtifact& Artifact = OutPlan.Artifacts.AddDefaulted_GetRef();
		Artifact.Entry = Entry;
		Artifact.ArtifactUrl = BaseUrl + Entry.Path;
		Artifact.InstalledPath = DestinationDirectory / FPaths::GetCleanFilename(Entry.Path);
		const FString SidecarPath = Artifact.InstalledPath + TEXT(".json");
		FASDInstalledPSDB InstalledRecord;
		FString SidecarError;
		Artifact.bUpdateRequired = true;
		if (PlatformFile.FileExists(*Artifact.InstalledPath) && PlatformFile.FileExists(*SidecarPath) &&
			ReadASDInstalledPSDB(SidecarPath, InstalledRecord, SidecarError) &&
			InstalledRecord.ApplicationId == OutPlan.Manifest.Identity.AppName &&
			InstalledRecord.AdapterFamily == LocalAdapter.AdapterFamily &&
			InstalledRecord.ABI == Entry.ABI && InstalledRecord.PSDBId == Entry.PSDBId)
		{
			Artifact.bUpdateRequired = false;
		}
		UE_LOGF(LogASDCore, Display, "ASD download: selected '%ls', ABI %llu",
			*Entry.Path, static_cast<unsigned long long>(Entry.ABI));
	}
	return true;
}

FASDPSDBFinalizeResult FinalizePSDBDownload(
	const FASDPSDBDownloadPlan& Plan,
	const FASDPSDBDownloadArtifact& Artifact,
	const FString& DownloadedArtifactPath)
{
	if (!Artifact.bUpdateRequired)
	{
		return { EASDPSDBFinalizeStatus::AlreadyCurrent, FString() };
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	FIoHash ArtifactId;
	int64 ArtifactSize = 0;
	if (!HashFileContents(DownloadedArtifactPath, ArtifactId, ArtifactSize))
	{
		FString Error = FString::Printf(TEXT("Could not read downloaded artifact '%s' for hashing"), *DownloadedArtifactPath);
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
		return { EASDPSDBFinalizeStatus::ArtifactReadFailed, MoveTemp(Error) };
	}
	if ((Artifact.Entry.ArtifactSize >= 0 && ArtifactSize != Artifact.Entry.ArtifactSize) ||
		(!Artifact.Entry.ArtifactId.IsZero() && ArtifactId != Artifact.Entry.ArtifactId))
	{
		FString Error = FString::Printf(TEXT("Artifact '%s' size or hash does not match the manifest"), *Artifact.Entry.Path);
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
		return { EASDPSDBFinalizeStatus::ArtifactIntegrityFailed, MoveTemp(Error) };
	}

	if (!DecompressFileInPlace(DownloadedArtifactPath, PSDBCompressedMagic))
	{
		FString Error = FString::Printf(TEXT("Artifact '%s' decompression failed"), *Artifact.Entry.Path);
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
		return { EASDPSDBFinalizeStatus::DecompressionFailed, MoveTemp(Error) };
	}

	FIoHash PSDBId;
	int64 PSDBSize = 0;
	if (!HashFileContents(DownloadedArtifactPath, PSDBId, PSDBSize))
	{
		FString Error = FString::Printf(TEXT("Could not read decompressed PSDB '%s' for hashing"), *DownloadedArtifactPath);
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
		return { EASDPSDBFinalizeStatus::PSDBReadFailed, MoveTemp(Error) };
	}
	if ((Artifact.Entry.PSDBSize >= 0 && PSDBSize != Artifact.Entry.PSDBSize) ||
		(!Artifact.Entry.PSDBId.IsZero() && PSDBId != Artifact.Entry.PSDBId))
	{
		FString Error = FString::Printf(TEXT("PSDB '%s' size or hash after decompression does not match the manifest"), *Artifact.Entry.Path);
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
		return { EASDPSDBFinalizeStatus::PSDBIntegrityFailed, MoveTemp(Error) };
	}

	FString InstallError;
	if (!ReplaceFileWithBackup(Artifact.InstalledPath, DownloadedArtifactPath, InstallError))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: could not install artifact '%ls': %ls", *Artifact.Entry.Path, *InstallError);
		return { EASDPSDBFinalizeStatus::InstallFailed, MoveTemp(InstallError) };
	}
	const FString InstalledFilename = FPaths::GetCleanFilename(Artifact.Entry.Path);
	const FString SidecarPath = Artifact.InstalledPath + TEXT(".json");
	PlatformFile.DeleteFile(*(Plan.DestinationDirectory / TEXT("installed.json")));
	PlatformFile.DeleteFile(*SidecarPath);
	FASDInstalledPSDB NewRecord;
	NewRecord.ApplicationId = Plan.Manifest.Identity.AppName;
	NewRecord.AdapterFamily = Plan.SelectedAdapterFamily;
	NewRecord.ABI = Artifact.Entry.ABI;
	NewRecord.PSDBId = PSDBId;
	NewRecord.InstalledFile = InstalledFilename;
	FString SidecarError;
	if (!WriteASDInstalledPSDB(SidecarPath, NewRecord, SidecarError))
	{
		// Installed but unrecorded: the next boot cannot tell it is current and will refetch it.
		UE_LOGF(LogASDCore, Warning, "ASD download: installed '%ls' but could not write sidecar '%ls': %ls", *Artifact.InstalledPath, *SidecarPath, *SidecarError);
		return { EASDPSDBFinalizeStatus::InstalledButUnrecorded, MoveTemp(SidecarError) };
	}

	UE_LOGF(LogASDCore, Display, "ASD download: installed '%ls'", *Artifact.InstalledPath);
	return { EASDPSDBFinalizeStatus::Succeeded, FString() };
}

bool DownloadPSDBForLocalAdapter(
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory)
{
	TArray<uint8> ManifestData;
	FString DownloadError;
	if (!DownloadUrlBlocking(ManifestUrl, ManifestData, DownloadError, 0.0))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: manifest request failed: %ls", *DownloadError);
		return false;
	}

	FASDPSDBDownloadPlan Plan;
	if (!ResolvePSDBDownloadPlan(ManifestData, ManifestUrl, ExpectedIdentity, LocalAdapter, DestinationDirectory, Plan, DownloadError))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *DownloadError);
		return false;
	}

	bool bAllArtifactsSucceeded = true;
	for (const FASDPSDBDownloadArtifact& Artifact : Plan.Artifacts)
	{
		if (!Artifact.bUpdateRequired)
		{
			continue;
		}

		TArray<uint8> ArtifactData;
		FString ArtifactError;
		const FString DownloadedArtifactPath = Artifact.InstalledPath + TEXT(".tmp.download");
		if (!DownloadUrlBlocking(Artifact.ArtifactUrl, ArtifactData, ArtifactError, 0.0))
		{
			UE_LOGF(LogASDCore, Warning, "ASD download: artifact '%ls' request failed: %ls", *Artifact.Entry.Path, *ArtifactError);
			bAllArtifactsSucceeded = false;
			continue;
		}
		if (!FFileHelper::SaveArrayToFile(ArtifactData, *DownloadedArtifactPath))
		{
			UE_LOGF(LogASDCore, Warning, "ASD download: could not save artifact '%ls'", *Artifact.Entry.Path);
			FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*DownloadedArtifactPath);
			bAllArtifactsSucceeded = false;
			continue;
		}
		const FASDPSDBFinalizeResult Finalized = FinalizePSDBDownload(Plan, Artifact, DownloadedArtifactPath);
		FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*DownloadedArtifactPath);
		if (!Finalized.IsSuccess())
		{
			UE_LOGF(LogASDCore, Warning, "ASD download: artifact '%ls' finalization failed: %ls", *Artifact.Entry.Path, *Finalized.Error);
			bAllArtifactsSucceeded = false;
		}
	}

	return bAllArtifactsSucceeded;
}

}
