// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDPSDBDownload.h"
#include "ASDPSDBManifest.h"
#include "ASDPSDBRegistration.h"
#include "ASDJsonUtils.h"

#include "ASDCoreLog.h"
#include "ASDCompression.h"
#include "ASDUtils.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeBool.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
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

	/** The distribution points endpoint from the packaged ASD.ini, written per build next to PSDBManifestPath.
	 *  Read from ASD.ini rather than engine config so it reaches every packaged project, including those
	 *  without binary config. Empty when not configured or not https. */
	static FString GetDistributionPointsUrl()
	{
		FConfigFile ASDConfig;
		FString Url;
		if (!FConfigCacheIni::LoadLocalIniFile(ASDConfig, TEXT("ASD"), /*bIsBaseIniName*/ false)
			|| !ASDConfig.GetString(TEXT("ASD"), TEXT("DistributionPointsUrl"), Url))
		{
			return FString();
		}

		Url.TrimStartAndEndInline();
		if (!Url.IsEmpty() && !Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase))
		{
			UE_LOGF(LogASDCore, Warning, "Ignoring non-https distribution points URL: %ls", *Url);
			return FString();
		}
		return Url;
	}

	/** Normalize one CDN root to end in '/'. Accepts a plain https root: a host, no userinfo, no query or
	 *  fragment. bAllowLoopbackHttp also accepts http://127.0.0.1[:port] for a locally hosted test CDN. */
	static bool TryNormalizeCdnRoot(const FString& RawRoot, bool bAllowLoopbackHttp, FString& OutRoot)
	{
		FString Root = RawRoot.TrimStartAndEnd();
		const TCHAR* HttpsPrefix = TEXT("https://");
		const TCHAR* HttpPrefix = TEXT("http://");
		const bool bIsHttps = Root.StartsWith(HttpsPrefix, ESearchCase::IgnoreCase);
		const bool bIsHttp = !bIsHttps && Root.StartsWith(HttpPrefix, ESearchCase::IgnoreCase);
		if (!bIsHttps && !(bIsHttp && bAllowLoopbackHttp))
		{
			return false;
		}
		if (Root.Contains(TEXT("?")) || Root.Contains(TEXT("#")) || Root.Contains(TEXT("\\")) || Root.Contains(TEXT(" ")))
		{
			return false;
		}

		// Compare the parsed authority rather than a prefix. Everything before an '@' is userinfo, so
		// "http://127.0.0.1:80@example.com/" has host example.com and would pass a prefix test.
		const int32 AuthorityStart = FCString::Strlen(bIsHttps ? HttpsPrefix : HttpPrefix);
		int32 AuthorityEnd = Root.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, AuthorityStart);
		if (AuthorityEnd == INDEX_NONE)
		{
			AuthorityEnd = Root.Len();
		}
		const FString Authority = Root.Mid(AuthorityStart, AuthorityEnd - AuthorityStart);
		if (Authority.IsEmpty() || Authority.Contains(TEXT("@")))
		{
			return false;
		}

		if (bIsHttp)
		{
			// The literal address is required rather than "localhost": that name resolves through the hosts
			// file and may land on ::1, so it is not reliably the loopback interface this exception intends.
			// The port must be numeric, otherwise "127.0.0.1:80.example.com" would read as loopback.
			FString Host;
			FString Port;
			if (!Authority.Split(TEXT(":"), &Host, &Port))
			{
				Host = Authority;
			}
			if (Host != TEXT("127.0.0.1") || !(Port.IsEmpty() || Port.IsNumeric()))
			{
				return false;
			}
		}

		if (!Root.EndsWith(TEXT("/")))
		{
			Root += TEXT("/");
		}
		OutRoot = MoveTemp(Root);
		return true;
	}

	/** Parse a distribution points response into ordered CDN roots. The format is documented on
	 *  DownloadPSDBManifest in ASDPSDBDownload.h. Fails when no usable root remains. */
	static bool ParseDistributionRoots(TConstArrayView<uint8> ResponseData, TArray<FString>& OutRoots, FString& OutError)
	{
		OutRoots.Reset();

		const FUTF8ToTCHAR ResponseText(reinterpret_cast<const ANSICHAR*>(ResponseData.GetData()), ResponseData.Num());
		const FString Json = FString::ConstructFromPtrSize(ResponseText.Get(), ResponseText.Length());
		TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(Json);
		TSharedPtr<FJsonObject> RootObject;
		const TArray<TSharedPtr<FJsonValue>>* Distributions = nullptr;
		if (!FJsonSerializer::Deserialize(JsonReader, RootObject) || !RootObject.IsValid()
			|| !RootObject->TryGetArrayField(TEXT("distributions"), Distributions))
		{
			OutError = TEXT("distribution points response has no 'distributions' array");
			return false;
		}

		for (const TSharedPtr<FJsonValue>& Value : *Distributions)
		{
			FString RawRoot;
			FString Root;
			if (!Value.IsValid() || !Value->TryGetString(RawRoot) || !TryNormalizeCdnRoot(RawRoot, /*bAllowLoopbackHttp*/ false, Root))
			{
				UE_LOGF(LogASDCore, Warning, "ASD download: ignoring invalid distribution root '%ls'", *RawRoot);
				continue;
			}
			OutRoots.AddUnique(Root);
		}

		if (OutRoots.IsEmpty())
		{
			OutError = TEXT("distribution points response has no usable https root");
			return false;
		}
		return true;
	}

	static bool FetchDistributionRoots(const FString& EndpointUrl, double TimeoutSeconds, TArray<FString>& OutRoots, FString& OutError)
	{
		OutRoots.Reset();

		TArray<uint8> ResponseData;
		if (!DownloadUrlBlocking(EndpointUrl, ResponseData, OutError, TimeoutSeconds))
		{
			OutError = FString::Printf(TEXT("distribution points request failed: %s"), *OutError);
			return false;
		}
		return ParseDistributionRoots(ResponseData, OutRoots, OutError);
	}

	/** CDN roots in preference order: the non-shipping -ASDCdnRoot= override (comma-separated), otherwise
	 *  the configured distribution-points service. An override with no usable root fails rather than
	 *  falling back, so a mistyped override cannot silently test against the live CDNs. */
	static bool ResolveCdnRoots(double TimeoutSeconds, TArray<FString>& OutRoots, FString& OutError)
	{
		OutRoots.Reset();

#if !UE_BUILD_SHIPPING
		FString OverrideRoots;
		if (FParse::Value(FCommandLine::Get(), TEXT("ASDCdnRoot="), OverrideRoots, /*bShouldStopOnSeparator*/ false))
		{
			TArray<FString> RawRoots;
			OverrideRoots.ParseIntoArray(RawRoots, TEXT(","));
			for (const FString& RawRoot : RawRoots)
			{
				FString Root;
				if (!TryNormalizeCdnRoot(RawRoot, /*bAllowLoopbackHttp*/ true, Root))
				{
					UE_LOGF(LogASDCore, Warning, "ASD download: ignoring invalid -ASDCdnRoot= entry '%ls'", *RawRoot);
					continue;
				}
				OutRoots.AddUnique(Root);
			}

			if (OutRoots.IsEmpty())
			{
				OutError = TEXT("-ASDCdnRoot= has no usable root");
				return false;
			}
			UE_LOGF(LogASDCore, Verbose, "ASD download: CDN roots from command line: %ls", *FString::Join(OutRoots, TEXT(", ")));
			return true;
		}
#endif

		const FString EndpointUrl = GetDistributionPointsUrl();
		if (EndpointUrl.IsEmpty())
		{
			OutError = TEXT("no distribution points endpoint is configured (ASD.ini DistributionPointsUrl)");
			return false;
		}
		return FetchDistributionRoots(EndpointUrl, TimeoutSeconds, OutRoots, OutError);
	}

	bool DownloadPSDBManifest(
		const FString& ManifestPath,
		double TimeoutSeconds,
		FASDPSDBRemoteManifest& OutManifest,
		FString& OutError)
	{
		OutManifest = FASDPSDBRemoteManifest();
		if (ManifestPath.IsEmpty())
		{
			OutError = TEXT("no PSDB manifest path is configured");
			return false;
		}

		// Discovery and CDN failover share one budget because callers can block pre-RHI startup.
		const double EffectiveTimeoutSeconds = TimeoutSeconds > 0.0 ? TimeoutSeconds : RequestTimeoutSeconds;
		const double DeadlineSeconds = FPlatformTime::Seconds() + EffectiveTimeoutSeconds;
		TArray<FString> Roots;
		if (!ResolveCdnRoots(EffectiveTimeoutSeconds, Roots, OutError))
		{
			return false;
		}

		const FString ManifestDirectory = FPaths::GetPath(ManifestPath);
		TStringBuilder<512> Errors;
		for (const FString& Root : Roots)
		{
			const double RemainingSeconds = DeadlineSeconds - FPlatformTime::Seconds();
			if (RemainingSeconds <= 0.0)
			{
				// A non-positive timeout would restart DownloadUrlBlocking's default budget.
				Errors << (Errors.Len() > 0 ? TEXT("; ") : TEXT("")) << TEXT("PSDB manifest discovery timed out");
				break;
			}

			const FString BaseUrl = ManifestDirectory.IsEmpty() ? Root : Root + ManifestDirectory + TEXT("/");
			const FString ManifestUrl = Root + ManifestPath;
			FString AttemptError;
			TArray<uint8> Data;
			if (DownloadUrlBlocking(ManifestUrl, Data, AttemptError, RemainingSeconds))
			{
				// A truncated or garbled body from one CDN should not hide a good copy on the next.
				if (ParseASDPSDBManifest(Data, OutManifest.Manifest, AttemptError))
				{
					OutManifest.BaseUrl = BaseUrl;
					return true;
				}
			}

			UE_LOGF(LogASDCore, Log, "ASD download: manifest '%ls' failed: %ls", *ManifestUrl, *AttemptError);
			Errors << (Errors.Len() > 0 ? TEXT("; ") : TEXT("")) << ManifestUrl << TEXT(": ") << AttemptError;
		}

		OutManifest = FASDPSDBRemoteManifest();
		OutError = Errors.ToString();
		return false;
	}

	FString GetArtifactUrl(const FASDPSDBDownloadPlan& Plan, const FASDPSDBDownloadArtifact& Artifact)
	{
		return Plan.BaseUrl + Artifact.Entry.Path;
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
	const FASDPSDBRemoteManifest& RemoteManifest,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory,
	FASDPSDBDownloadPlan& OutPlan,
	FString& OutError)
{
	OutPlan = FASDPSDBDownloadPlan();
	OutError.Reset();
	if (RemoteManifest.BaseUrl.IsEmpty())
	{
		OutError = TEXT("No PSDB manifest base URL is available");
		return false;
	}
	OutPlan.Manifest = RemoteManifest.Manifest;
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
		const FString Filename = GetASDPSDBLogicalFilename(Entry);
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
	OutPlan.BaseUrl = RemoteManifest.BaseUrl;

	TArray<FString> SortedFilenames;
	BestEntryByFilename.GetKeys(SortedFilenames);
	SortedFilenames.Sort();
	for (const FString& Filename : SortedFilenames)
	{
		const FASDPSDBManifestEntry& Entry = OutPlan.Manifest.Files[BestEntryByFilename[Filename]];
		FASDPSDBDownloadArtifact& Artifact = OutPlan.Artifacts.AddDefaulted_GetRef();
		Artifact.Entry = Entry;
		Artifact.InstalledPath = DestinationDirectory / Filename;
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

FASDPSDBFinalizeResult VerifyPSDBDownload(
	const FASDPSDBManifestEntry& Entry,
	const FString& DownloadedArtifactPath)
{
	switch (Entry.Kind)
	{
	case EASDPSDBArtifactKind::Psdb:
	{
		FIoHash ArtifactId;
		int64 ArtifactSize = 0;
		if (!HashFileContents(DownloadedArtifactPath, ArtifactId, ArtifactSize))
		{
			FString Error = FString::Printf(TEXT("Could not read downloaded artifact '%s' for hashing"), *DownloadedArtifactPath);
			UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
			return { EASDPSDBFinalizeStatus::ArtifactReadFailed, MoveTemp(Error) };
		}
		if ((Entry.ArtifactSize >= 0 && ArtifactSize != Entry.ArtifactSize) ||
			(!Entry.ArtifactId.IsZero() && ArtifactId != Entry.ArtifactId))
		{
			FString Error = FString::Printf(TEXT("Artifact '%s' size or hash does not match the manifest"), *Entry.Path);
			UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
			return { EASDPSDBFinalizeStatus::ArtifactIntegrityFailed, MoveTemp(Error) };
		}
		break;
	}
	case EASDPSDBArtifactKind::Bpt:
		// ArtifactId/ArtifactSize describe the .manifest, verified by the caller before BuildPatchServices
		// used it; BPS hash-checked each chunk. The input is the reconstructed PSDB file, so the PSDBId
		// check below closes the chain.
		break;
	}

	if (!DecompressFileInPlace(DownloadedArtifactPath, PSDBCompressedMagic))
	{
		FString Error = FString::Printf(TEXT("Artifact '%s' decompression failed"), *Entry.Path);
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
	if ((Entry.PSDBSize >= 0 && PSDBSize != Entry.PSDBSize) ||
		(!Entry.PSDBId.IsZero() && PSDBId != Entry.PSDBId))
	{
		FString Error = FString::Printf(TEXT("PSDB '%s' size or hash after decompression does not match the manifest"), *Entry.Path);
		UE_LOGF(LogASDCore, Warning, "ASD download: %ls", *Error);
		return { EASDPSDBFinalizeStatus::PSDBIntegrityFailed, MoveTemp(Error) };
	}

	return { EASDPSDBFinalizeStatus::Succeeded, FString() };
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

	FASDPSDBFinalizeResult Verified = VerifyPSDBDownload(Artifact.Entry, DownloadedArtifactPath);
	if (!Verified.IsSuccess())
	{
		return Verified;
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	FString InstallError;
	if (!ReplaceFileWithBackup(Artifact.InstalledPath, DownloadedArtifactPath, InstallError))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: could not install artifact '%ls': %ls", *Artifact.Entry.Path, *InstallError);
		return { EASDPSDBFinalizeStatus::InstallFailed, MoveTemp(InstallError) };
	}
	const FString InstalledFilename = GetASDPSDBLogicalFilename(Artifact.Entry);
	const FString SidecarPath = Artifact.InstalledPath + TEXT(".json");
	PlatformFile.DeleteFile(*(Plan.DestinationDirectory / TEXT("installed.json")));
	PlatformFile.DeleteFile(*SidecarPath);
	FASDInstalledPSDB NewRecord;
	NewRecord.ApplicationId = Plan.Manifest.Identity.AppName;
	NewRecord.AdapterFamily = Plan.SelectedAdapterFamily;
	NewRecord.ABI = Artifact.Entry.ABI;
	NewRecord.PSDBId = Artifact.Entry.PSDBId;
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
	const FString& ManifestPath,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory)
{
	FString DownloadError;
	FASDPSDBRemoteManifest RemoteManifest;
	if (!DownloadPSDBManifest(ManifestPath, 0.0, RemoteManifest, DownloadError))
	{
		UE_LOGF(LogASDCore, Warning, "ASD download: manifest request failed: %ls", *DownloadError);
		return false;
	}

	FASDPSDBDownloadPlan Plan;
	if (!ResolvePSDBDownloadPlan(RemoteManifest, ExpectedIdentity, LocalAdapter, DestinationDirectory, Plan, DownloadError))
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
		// Reconstructing a bpt package needs BuildPatchServices, which only PSDBDownloader links.
		if (Artifact.Entry.Kind == EASDPSDBArtifactKind::Bpt)
		{
			UE_LOGF(LogASDCore, Warning, "ASD download: skipping '%ls': bpt payloads need PSDBDownloader", *Artifact.Entry.Path);
			bAllArtifactsSucceeded = false;
			continue;
		}

		TArray<uint8> ArtifactData;
		FString ArtifactError;
		const FString DownloadedArtifactPath = Artifact.InstalledPath + TEXT(".tmp.download");
		if (!DownloadUrlBlocking(GetArtifactUrl(Plan, Artifact), ArtifactData, ArtifactError, 0.0))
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
