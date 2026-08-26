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
#include "Misc/CommandLine.h"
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
		TArray<uint8> Data;
		FString Error;
	};

	static bool WaitForRequest(const TSharedRef<IHttpRequest>& Request, TArray<uint8>& OutData, FString& OutError)
	{
		TSharedRef<FHttpRequestState, ESPMode::ThreadSafe> State = MakeShared<FHttpRequestState, ESPMode::ThreadSafe>();

		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
		Request->OnProcessRequestComplete().BindLambda(
			[State](FHttpRequestPtr, FHttpResponsePtr Response, bool bWasSuccessful)
			{
				State->bSucceeded = bWasSuccessful && Response.IsValid() && EHttpResponseCodes::IsOk(Response->GetResponseCode());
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
			if (FPlatformTime::Seconds() - StartSeconds >= RequestTimeoutSeconds)
			{
				Request->CancelRequest();
				OutError = TEXT("HTTP request timed out");
				return false;
			}
			FPlatformProcess::Sleep(RequestPollSeconds);
		}

		if (!State->bSucceeded)
		{
			OutError = State->Error;
			return false;
		}

		OutData = MoveTemp(State->Data);
		return true;
	}

	/** Replace DestinationPath with SourcePath using the best replacement semantics available through
	 *  IPlatformFile. MoveFile cannot replace an existing destination, so preserve the old file in a
	 *  backup, install the verified temporary file, and restore the backup if installation fails.
	 *  This is not crash-safe between the backup and install steps, but a later boot can recover by
	 *  downloading the artifact again. */
	static bool ReplaceFileWithBackup(
		IPlatformFile& PlatformFile,
		const FString& DestinationPath,
		const FString& SourcePath,
		FString& OutError)
	{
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

	static bool DownloadUrl(const FString& Url, TArray<uint8>& OutData, FString& OutError)
	{
		FHttpModule& HttpModule = FModuleManager::LoadModuleChecked<FHttpModule>(TEXT("HTTP"));
		FHttpRequestRef Request = HttpModule.CreateRequest();
		Request->SetURL(Url);
		Request->SetVerb(TEXT("GET"));
		return WaitForRequest(Request, OutData, OutError);
	}

bool DownloadPSDBForLocalAdapter(
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory,
	FASDDownloadResult& OutResult)
{
	OutResult = FASDDownloadResult();
	OutResult.SelectedAdapterFamily = LocalAdapter.AdapterFamily;

	TArray<uint8> ManifestData;
	if (!DownloadUrl(ManifestUrl, ManifestData, OutResult.Error))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: manifest request failed: %ls", *OutResult.Error);
		return false;
	}

	ASDCore::FASDPSDBManifest Manifest;
	if (!ASDCore::ParseASDPSDBManifest(ManifestData, Manifest, OutResult.Error))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *OutResult.Error);
		return false;
	}

	if (Manifest.Identity.AppName != ExpectedIdentity.AppName ||
		/*Manifest.Identity.ExeFilename != ExpectedIdentity.ExeFilename ||*/ // Doesn't need to match (perhaps subset check or something?)
		Manifest.Identity.EngineName != ExpectedIdentity.EngineName ||
		/*Manifest.Identity.AppVersion != ExpectedIdentity.AppVersion ||*/ // Also doesn't need to match
		Manifest.Identity.EngineVersion != ExpectedIdentity.EngineVersion)
	{
		OutResult.Error = TEXT("PSDB manifest application identity does not match the running application");
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *OutResult.Error);
		return false;
	}

	const FString SanitizedAdapterFamily = SanitizeAdapterFamilyName(LocalAdapter.AdapterFamily);
	const ASDCore::FASDPSDBManifestEntry* SelectedEntry = nullptr;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Manifest.Files)
	{
		const FString EntryFamily = SanitizeAdapterFamilyName(Entry.AdapterFamily);
		if (EntryFamily == SanitizedAdapterFamily &&
			Entry.ABI >= LocalAdapter.MinABIVersion &&
			Entry.ABI <= LocalAdapter.MaxABIVersion &&
			(SelectedEntry == nullptr || Entry.ABI > SelectedEntry->ABI))
		{
			SelectedEntry = &Entry;
		}
	}

	if (SelectedEntry == nullptr)
	{
		OutResult.Error = FString::Printf(
			TEXT("No PSDB matches adapter '%s' (sanitized '%s'), ABI range [%llu, %llu]"),
			*LocalAdapter.AdapterFamily,
			*SanitizedAdapterFamily,
			static_cast<unsigned long long>(LocalAdapter.MinABIVersion),
			static_cast<unsigned long long>(LocalAdapter.MaxABIVersion));
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *OutResult.Error);
		return false;
	}

	OutResult.SelectedABI = SelectedEntry->ABI;
	const FString InstalledPath = DestinationDirectory / TEXT("default.psdb");
	const FString SidecarPath = DestinationDirectory / TEXT("installed.json");
	OutResult.InstalledPath = InstalledPath;
	UE_LOGF(LogASDCore, Display, "ASD download: selected '%ls', ABI %llu",
		*SelectedEntry->AdapterFamily,
		static_cast<unsigned long long>(SelectedEntry->ABI));

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	ASDCore::FASDInstalledPSDB InstalledRecord;
	FString SidecarError;
	if (PlatformFile.FileExists(*InstalledPath) &&
		PlatformFile.FileExists(*SidecarPath) &&
		ReadASDInstalledPSDB(SidecarPath, InstalledRecord, SidecarError) &&
		InstalledRecord.ApplicationId == Manifest.Identity.AppName &&
		InstalledRecord.AdapterFamily == LocalAdapter.AdapterFamily &&
		InstalledRecord.ABI == SelectedEntry->ABI &&
		InstalledRecord.PSDBId == SelectedEntry->PSDBId)
	{
		UE_LOGF(LogASDCore, Display, "ASD download: PSDB already exists at '%ls' with matching psdbId", *InstalledPath);
		return true;
	}

	if (!PlatformFile.CreateDirectoryTree(*DestinationDirectory))
	{
		OutResult.Error = FString::Printf(TEXT("Could not create PSDB directory '%ls'"), *DestinationDirectory);
		return false;
	}

	FString ManifestBaseUrl = ManifestUrl;
	if (int32 QueryIndex = INDEX_NONE; ManifestBaseUrl.FindChar(TEXT('?'), QueryIndex))
	{
		ManifestBaseUrl.LeftInline(QueryIndex);
	}
	if (int32 FragmentIndex = INDEX_NONE; ManifestBaseUrl.FindChar(TEXT('#'), FragmentIndex))
	{
		ManifestBaseUrl.LeftInline(FragmentIndex);
	}

	int32 SlashIndex = INDEX_NONE;
	if (!ManifestBaseUrl.FindLastChar(TEXT('/'), SlashIndex))
	{
		OutResult.Error = TEXT("PSDB manifest URL has no path separator");
		return false;
	}
	const FString BaseUrl = ManifestBaseUrl.Left(SlashIndex + 1);
	const FString PSDBUrl = BaseUrl + SelectedEntry->Path;
	TArray<uint8> PSDBData;
	if (!DownloadUrl(PSDBUrl, PSDBData, OutResult.Error))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: PSDB request failed: %ls", *OutResult.Error);
		return false;
	}

	if (SelectedEntry->ArtifactSize >= 0 && PSDBData.Num() != SelectedEntry->ArtifactSize)
	{
		OutResult.Error = FString::Printf(TEXT("PSDB artifact size mismatch: expected %lld bytes, received %d"), SelectedEntry->ArtifactSize, PSDBData.Num());
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *OutResult.Error);
		return false;
	}

	const FString TempPath = InstalledPath + TEXT(".tmp");
	PlatformFile.DeleteFile(*TempPath);
	if (!FFileHelper::SaveArrayToFile(PSDBData, *TempPath))
	{
		OutResult.Error = FString::Printf(TEXT("Could not write temporary PSDB '%ls'"), *TempPath);
		return false;
	}

	FIoHash ArtifactId;
	int64 ArtifactSize = 0;
	if (!ASDCore::HashFileContents(TempPath, ArtifactId, ArtifactSize) ||
		(!SelectedEntry->ArtifactId.IsZero() && ArtifactId != SelectedEntry->ArtifactId))
	{
		PlatformFile.DeleteFile(*TempPath);
		OutResult.Error = TEXT("Downloaded PSDB artifact hash verification failed");
		return false;
	}

	if (!ASDCore::DecompressFileInPlace(TempPath, ASDCore::PSDBCompressedMagic))
	{
		PlatformFile.DeleteFile(*TempPath);
		OutResult.Error = TEXT("PSDB decompression failed");
		return false;
	}

	FIoHash PSDBId;
	int64 PSDBSize = 0;
	if (!ASDCore::HashFileContents(TempPath, PSDBId, PSDBSize) ||
		(SelectedEntry->PSDBSize >= 0 && PSDBSize != SelectedEntry->PSDBSize) ||
		(!SelectedEntry->PSDBId.IsZero() && PSDBId != SelectedEntry->PSDBId))
	{
		PlatformFile.DeleteFile(*TempPath);
		OutResult.Error = TEXT("Decompressed PSDB verification failed");
		return false;
	}

	if (!ReplaceFileWithBackup(PlatformFile, InstalledPath, TempPath, OutResult.Error))
	{
		return false;
	}
	PlatformFile.DeleteFile(*SidecarPath);

	ASDCore::FASDInstalledPSDB NewRecord;
	NewRecord.ApplicationId = Manifest.Identity.AppName;
	NewRecord.AdapterFamily = LocalAdapter.AdapterFamily;
	NewRecord.ABI = SelectedEntry->ABI;
	NewRecord.PSDBId = PSDBId;
	NewRecord.InstalledFile = TEXT("default.psdb");
	FString WriteSidecarError;
	if (!WriteASDInstalledPSDB(SidecarPath, NewRecord, WriteSidecarError))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: installed PSDB but could not write sidecar: %ls", *WriteSidecarError);
	}

	OutResult.bDownloaded = true;
	UE_LOGF(LogASDCore, Display, "ASD download: installed '%ls'", *InstalledPath);
	return true;
}

}
