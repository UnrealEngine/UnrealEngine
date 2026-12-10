// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationVendorSmartling.h"

#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Guid.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "LocalizationHttpBatch.h"
#include "LocalizationPortableObjectHash.h"
#include "LocalizationFileUtil.h"
#include "LocalizationVendorSmartlingNaming.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationSmartling, Log, All);
namespace LocalizationSmartlingPrivate
{
	static constexpr int32 LocalizationLogIdentifier = 304;

	static const TCHAR* ApiRoot = TEXT("https://api.smartling.com");

	/** Smartling caps the file list page size at 100. */
	static constexpr int32 FileListPageSize = 100;

	static constexpr int32 MaxTries = 5;

	/** Size first: a changed translation almost always changes the length, and a stat beats reading hundreds of kilobytes. */
	static bool FileAlreadyHasContents(const FString& FilePath, const TArray<uint8>& Contents)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.FileSize(*FilePath) != Contents.Num())
		{
			return false;
		}

		TArray<uint8> ExistingContents;
		if (!FFileHelper::LoadFileToArray(ExistingContents, *FilePath))
		{
			return false;
		}

		return ExistingContents == Contents;
	}

	/** Whether a download says what the file held says, by content rather than bytes, so one that differs only in its
	 * header's timestamp or in how it wraps long strings has nothing for an import to take. A file that cannot be read
	 * counts as different, as nothing can be said about it. */
	static bool HoldsSameTranslations(const FString& FilePath, const TArray<uint8>& Contents)
	{
		FString HeldText;
		if (!FFileHelper::LoadFileToString(HeldText, *FilePath))
		{
			return false;
		}

		FString DownloadedText;
		FFileHelper::BufferToString(DownloadedText, Contents.GetData(), Contents.Num());

		return UE::Localization::Pipeline::HashPortableObjectContent(HeldText) == UE::Localization::Pipeline::HashPortableObjectContent(DownloadedText);
	}

	/** Slack on a token's lifetime: starting a request with a second of validity left means it expires in flight. */
	static constexpr int32 TokenExpirySlackSeconds = 30;

	/** Unwraps Smartling's { "response": { "data": ... } } envelope. */
	static TSharedPtr<FJsonObject> ParseResponseData(const FString& ResponseString)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseString);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject>* Response = nullptr;
		if (!Root->TryGetObjectField(TEXT("response"), Response) || !Response)
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject>* Data = nullptr;
		if (!(*Response)->TryGetObjectField(TEXT("data"), Data) || !Data)
		{
			return nullptr;
		}

		return *Data;
	}

	/** Smartling reports why a request failed inside the same envelope; pull those out for the log. */
	static FString DescribeRequestErrors(const FString& ResponseString)
	{
		if (ResponseString.TrimStartAndEnd().IsEmpty())
		{
			return FString();
		}

		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseString);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			return FString::Printf(TEXT("Unparseable Smartling error response: %s"), *ResponseString);
		}

		const TSharedPtr<FJsonObject>* Response = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Errors = nullptr;
		if (!Root->TryGetObjectField(TEXT("response"), Response) || !Response
			|| !(*Response)->TryGetArrayField(TEXT("errors"), Errors) || !Errors)
		{
			return FString::Printf(TEXT("Unparseable Smartling error response: %s"), *ResponseString);
		}

		TArray<FString> Described;
		for (const TSharedPtr<FJsonValue>& Error : *Errors)
		{
			const TSharedPtr<FJsonObject>* ErrorObject = nullptr;
			if (!Error.IsValid() || !Error->TryGetObject(ErrorObject) || !ErrorObject)
			{
				continue;
			}

			FString Key;
			FString Message;
			(*ErrorObject)->TryGetStringField(TEXT("key"), Key);
			(*ErrorObject)->TryGetStringField(TEXT("message"), Message);
			Described.Add(FString::Printf(TEXT("Key: %s Message: %s"), *Key, *Message));
		}

		return FString::Join(Described, TEXT("; "));
	}

	/** Reads a response's body as a string whether or not the request reached the server. */
	static FString GetResponseString(const FHttpResponsePtr& Response)
	{
		return Response.IsValid() ? Response->GetContentAsString() : FString();
	}

	static int32 GetResponseCode(const FHttpResponsePtr& Response)
	{
		return Response.IsValid() ? Response->GetResponseCode() : 0;
	}

}

namespace UE::Localization::Pipeline
{

FSmartlingVendor::FSmartlingVendor(FVendorContext InContext, FSmartlingConfig InConfig)
	: Context(MoveTemp(InContext))
	, Config(MoveTemp(InConfig))
{
	if (Context.LocalizationBranchName.IsEmpty())
	{
		UE_LOGF(LogLocalizationSmartling, Warning, "No localization branch name was given. The branch name is part of every Smartling file URI, so without one this run reads and writes the files of whichever branch last uploaded. Pass a localization branch to fix this.");
	}
}

bool FSmartlingVendor::Initialize()
{
	if (!Config.IsValid())
	{
		UE_LOGFMT(LogLocalizationSmartling, Error, "The Smartling configuration is incomplete, so no files can be exchanged.",
			("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
		);
		return false;
	}

	return EnsureAuthenticated();
}

void FSmartlingVendor::ApplyAuthorization(const FHttpRequestRef& Request) const
{
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("%s %s"), *AuthenticationToken.TokenType, *AuthenticationToken.AccessToken));
}

void FSmartlingVendor::RenewAuthentication()
{
	// As UAT does on a 401, which this mimics for now rather than doing better: the token is refreshed only if its own
	// lifetime says it has run out, so a request refused with a token that has not is resent with the same one
	EnsureAuthenticated();
}

bool FSmartlingVendor::EnsureAuthenticated()
{
	const FDateTime Now = FDateTime::UtcNow();

	if (AuthenticationToken.IsSet()
		&& AuthenticationToken.LastSuccessfulUpdateTime + FTimespan::FromSeconds(AuthenticationToken.ExpiresInSeconds - LocalizationSmartlingPrivate::TokenExpirySlackSeconds) > Now)
	{
		return true;
	}

	// A refresh is cheaper than a full authentication, but only while the refresh token itself is good.
	if (AuthenticationToken.IsSet()
		&& AuthenticationToken.LastSuccessfulUpdateTime + FTimespan::FromSeconds(AuthenticationToken.RefreshExpiresInSeconds) > Now
		&& RefreshAuthenticationToken())
	{
		return true;
	}

	return RequestAuthenticationToken();
}

namespace Private
{
	/** Sends one request and waits for it, for the calls that have nothing to run alongside them. A request refused
	 * with a 401 is sent again once RenewAuthorization, if given, has renewed what MakeRequest applies. */
	static bool SendBlocking(FHttpBatch::FRequestFactory MakeRequest, FHttpResponsePtr& OutResponse, TFunction<bool()> ShouldCancel, TFunction<void()> RenewAuthorization = nullptr)
	{
		// Shared with the completion rather than left on this stack, as a batch that gives up never calls it
		const TSharedRef<TPair<FHttpResponsePtr, bool>> Outcome = MakeShared<TPair<FHttpResponsePtr, bool>>(nullptr, false);

		FHttpBatch Batch;
		Batch.SetRenewAuthorization(MoveTemp(RenewAuthorization));
		Batch.SetShouldCancel(MoveTemp(ShouldCancel));
		Batch.Add(MoveTemp(MakeRequest), [Outcome](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			Outcome->Key = Response;
			Outcome->Value = bConnectedSuccessfully;
		});

		const bool bCompleted = Batch.Run();
		OutResponse = Outcome->Key;
		return bCompleted && Outcome->Value;
	}

	/** Reads an authentication token out of a successful auth or refresh response. */
	static bool ParseAuthenticationToken(const FString& ResponseString, FSmartlingAuthenticationToken& OutToken)
	{
		const TSharedPtr<FJsonObject> Data = LocalizationSmartlingPrivate::ParseResponseData(ResponseString);
		if (!Data.IsValid())
		{
			return false;
		}

		if (!Data->TryGetStringField(TEXT("accessToken"), OutToken.AccessToken))
		{
			return false;
		}

		Data->TryGetStringField(TEXT("refreshToken"), OutToken.RefreshToken);
		Data->TryGetStringField(TEXT("tokenType"), OutToken.TokenType);
		Data->TryGetNumberField(TEXT("expiresIn"), OutToken.ExpiresInSeconds);
		Data->TryGetNumberField(TEXT("refreshExpiresIn"), OutToken.RefreshExpiresInSeconds);

		if (OutToken.TokenType.IsEmpty())
		{
			OutToken.TokenType = TEXT("Bearer");
		}

		OutToken.LastSuccessfulUpdateTime = FDateTime::UtcNow();
		return true;
	}
}

bool FSmartlingVendor::RequestAuthenticationToken()
{
	FString RequestBody;
	{
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&RequestBody);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("userIdentifier"), Config.UserId);
		Writer->WriteValue(TEXT("userSecret"), Config.UserSecret);
		Writer->WriteObjectEnd();
		Writer->Close();
	}

	auto MakeRequest = [RequestBody]()
	{
		const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(FString::Printf(TEXT("%s/auth-api/v2/authenticate"), LocalizationSmartlingPrivate::ApiRoot));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetContentAsString(RequestBody);
		return Request;
	};

	FHttpResponsePtr Response;
	if (!Private::SendBlocking(MoveTemp(MakeRequest), Response, Context.ShouldCancel) || !EHttpResponseCodes::IsOk(LocalizationSmartlingPrivate::GetResponseCode(Response)))
	{
		UE_LOGFMT(LogLocalizationSmartling, Error, "Failed to retrieve a Smartling authentication token. {details}",
			("details", LocalizationSmartlingPrivate::DescribeRequestErrors(LocalizationSmartlingPrivate::GetResponseString(Response))),
			("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
		);
		return false;
	}

	if (!Private::ParseAuthenticationToken(LocalizationSmartlingPrivate::GetResponseString(Response), AuthenticationToken))
	{
		UE_LOGFMT(LogLocalizationSmartling, Error, "Smartling returned an authentication response that could not be read.",
			("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
		);
		return false;
	}

	UE_LOGF(LogLocalizationSmartling, Display, "Successfully retrieved a Smartling authentication token.");
	return true;
}

bool FSmartlingVendor::RefreshAuthenticationToken()
{
	if (AuthenticationToken.RefreshToken.IsEmpty())
	{
		return false;
	}

	FString RequestBody;
	{
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&RequestBody);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("refreshToken"), AuthenticationToken.RefreshToken);
		Writer->WriteObjectEnd();
		Writer->Close();
	}

	auto MakeRequest = [RequestBody]()
	{
		const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(FString::Printf(TEXT("%s/auth-api/v2/authenticate/refresh"), LocalizationSmartlingPrivate::ApiRoot));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetContentAsString(RequestBody);
		return Request;
	};

	FHttpResponsePtr Response;
	if (!Private::SendBlocking(MoveTemp(MakeRequest), Response, Context.ShouldCancel) || !EHttpResponseCodes::IsOk(LocalizationSmartlingPrivate::GetResponseCode(Response)))
	{
		// Not an error: the caller falls back to authenticating from scratch.
		UE_LOGF(LogLocalizationSmartling, Display, "Could not refresh the Smartling authentication token; authenticating again instead.");
		return false;
	}

	if (!Private::ParseAuthenticationToken(LocalizationSmartlingPrivate::GetResponseString(Response), AuthenticationToken))
	{
		return false;
	}

	UE_LOGF(LogLocalizationSmartling, Display, "Successfully refreshed the Smartling authentication token.");
	return true;
}

const TSet<FString, FLocKeySetFuncs>* FSmartlingVendor::GetOrFetchExistingFileUris()
{
	// Only a successful lookup is kept, so a transient failure costs one target its pre-filter rather than every target
	// the run has left
	if (!bExistingFileUrisAreValid)
	{
		bExistingFileUrisAreValid = FetchExistingFileUris(ExistingFileUris);

		if (bExistingFileUrisAreValid)
		{
			UE_LOGF(LogLocalizationSmartling, Display, "Found %d existing file(s) in Smartling project '%ls'.", ExistingFileUris.Num(), *Config.ProjectId);
		}
		else
		{
			UE_LOGF(LogLocalizationSmartling, Warning, "Could not list the files in Smartling project '%ls'. Downloads will not be pre-filtered, so files that were never uploaded will each cost a failed request.", *Config.ProjectId);
		}
	}

	return bExistingFileUrisAreValid ? &ExistingFileUris : nullptr;
}

bool FSmartlingVendor::FetchExistingFileUris(TSet<FString, FLocKeySetFuncs>& OutFileUris)
{
	OutFileUris.Reset();

	int32 Offset = 0;
	while (true)
	{
		if (!EnsureAuthenticated())
		{
			return false;
		}

		auto MakeRequest = [this, Offset]()
		{
			const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(FString::Printf(TEXT("%s/files-api/v2/projects/%s/files/list?limit=%d&offset=%d"),
				LocalizationSmartlingPrivate::ApiRoot, *Config.ProjectId, LocalizationSmartlingPrivate::FileListPageSize, Offset));
			Request->SetVerb(TEXT("GET"));
			ApplyAuthorization(Request);
			return Request;
		};

		FHttpResponsePtr Response;
		if (!Private::SendBlocking(MoveTemp(MakeRequest), Response, Context.ShouldCancel, [this]() { RenewAuthentication(); }) || !EHttpResponseCodes::IsOk(LocalizationSmartlingPrivate::GetResponseCode(Response)))
		{
			return false;
		}

		const TSharedPtr<FJsonObject> Data = LocalizationSmartlingPrivate::ParseResponseData(LocalizationSmartlingPrivate::GetResponseString(Response));
		if (!Data.IsValid())
		{
			return false;
		}

		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		// A successful response with no further items means everything has been collected, and so does one without the
		// list at all, as UAT reads it: mimicking UAT for now rather than doing better
		if (!Data->TryGetArrayField(TEXT("items"), Items) || !Items || Items->IsEmpty())
		{
			break;
		}

		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* ItemObject = nullptr;
			FString FileUri;
			if (Item.IsValid() && Item->TryGetObject(ItemObject) && ItemObject && (*ItemObject)->TryGetStringField(TEXT("fileUri"), FileUri))
			{
				OutFileUris.Add(MoveTemp(FileUri));
			}
		}

		// A short page is the end, and so is reaching the total, which a response without one makes zero, as in UAT:
		// mimicking UAT for now, such a response ends the list after its first page in both paths
		int32 TotalCount = 0;
		Data->TryGetNumberField(TEXT("totalCount"), TotalCount);

		Offset += Items->Num();
		if (Items->Num() < LocalizationSmartlingPrivate::FileListPageSize || Offset >= TotalCount)
		{
			break;
		}
	}

	return true;
}

FSmartlingVendor::FFileTransfer FSmartlingVendor::MakeFileTransfer(const FVendorTarget& Target, const FString& Culture, const FString& Platform, const FProjectImportExportInfo& Info) const
{
	FFileTransfer Transfer;
	Transfer.Culture = Culture;
	Transfer.Platform = Platform;

	// Shared with the project info, so the vendor and the steps cannot disagree about where a file is
	Transfer.LocalFilePath = Info.GetPortableObjectFilePath(Target.RootWorkingDirectory, Culture, Platform);
	Transfer.SmartlingFilename = MakeSmartlingFilename(Info.PortableObjectName, Platform, Target.RemoteFilenamePrefix);
	Transfer.SmartlingFileUri = MakeSmartlingFileUri(Transfer.SmartlingFilename, Context.LocalizationBranchName);

	return Transfer;
}

FVendorResult FSmartlingVendor::DownloadProject(const FVendorTarget& Target, const FProjectImportExportInfo& ImportInfo)
{
	FVendorResult Result;
	Result.bReportsChanges = true;

	UE_LOGF(LogLocalizationSmartling, Display, "Starting Smartling download for '%ls'.", *Target.ProjectName);
	const double StartTime = FPlatformTime::Seconds();

	if (!EnsureAuthenticated())
	{
		Result.bSucceeded = false;
		return Result;
	}

	// Knowing up front which files exist turns a failed round trip per never-uploaded file into nothing.
	const TSet<FString, FLocKeySetFuncs>* KnownFileUris = GetOrFetchExistingFileUris();

	TArray<FFileTransfer> Transfers;
	for (const FString& Culture : ImportInfo.CulturesToGenerate)
	{
		// The native culture is the source text; there is nothing to fetch back for it.
		if (Culture == ImportInfo.NativeCulture)
		{
			continue;
		}

		Transfers.Add(MakeFileTransfer(Target, Culture, FString(), ImportInfo));
		for (const FString& Platform : ImportInfo.SplitPlatformNames)
		{
			Transfers.Add(MakeFileTransfer(Target, Culture, Platform, ImportInfo));
		}
	}

	// Shared with the completions rather than left on this stack, as a batch that gives up never calls the ones still
	// outstanding
	const TSharedRef<FVendorResult> SharedResult = MakeShared<FVendorResult>(Result);

	// A cancelled batch returns false, so this target is reported incomplete, never successful; the run then fails on
	// the cancellation itself
	FHttpBatch Batch;
	Batch.SetRenewAuthorization([this]() { RenewAuthentication(); });
	Batch.SetShouldCancel(Context.ShouldCancel);
	for (const FFileTransfer& Transfer : Transfers)
	{
		if (KnownFileUris && !KnownFileUris->Contains(Transfer.SmartlingFileUri))
		{
			UE_LOGF(LogLocalizationSmartling, Display, "Skipping download of '%ls' (%ls). The file is not present in Smartling and may need uploading first.", *Transfer.SmartlingFileUri, *Transfer.Culture);
			++SharedResult->NumSkipped;
			continue;
		}

		// Built on each attempt rather than once, so a retry carries a freshly applied authorization
		// header - the token can expire mid-run on a project this size.
		auto MakeDownloadRequest = [this, Transfer]()
		{
			const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();

			// "published" approximates "translation finished": Smartling can be configured to publish at
			// any workflow step, so this follows that configuration rather than asking the API.
			Request->SetURL(FString::Printf(TEXT("%s/files-api/v2/projects/%s/locales/%s/file?fileUri=%s&retrievalType=published&includeOriginalStrings=false"),
				LocalizationSmartlingPrivate::ApiRoot,
				*Config.ProjectId,
				*ConvertCultureToSmartlingLocale(Transfer.Culture),
				*FGenericPlatformHttp::UrlEncode(Transfer.SmartlingFileUri)));
			Request->SetVerb(TEXT("GET"));
			ApplyAuthorization(Request);

			return Request;
		};

		Batch.Add(MoveTemp(MakeDownloadRequest), [SharedResult, Transfer, bIsRunningDryRun = Context.bIsRunningDryRun](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			FVendorResult& Result = *SharedResult;
			const int32 ResponseCode = LocalizationSmartlingPrivate::GetResponseCode(Response);
			if (!bConnectedSuccessfully || !EHttpResponseCodes::IsOk(ResponseCode))
			{
				UE_LOGFMT(LogLocalizationSmartling, Error, "Failed to download '{fileUri}' ({culture}). HTTP {responseCode}. {details}",
					("fileUri", Transfer.SmartlingFileUri),
					("culture", Transfer.Culture),
					("responseCode", ResponseCode),
					("details", LocalizationSmartlingPrivate::DescribeRequestErrors(LocalizationSmartlingPrivate::GetResponseString(Response))),
					("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
				);
				++Result.NumFailed;
				return;
			}

			// Most of a download is already what is checked in, so comparing first turns the common case into a read -
			// no read-only flag to clear, nothing for revision control to notice. Not in a dry run, which always writes
			// its _dryrun file, so that one an earlier run left is never read in place of this download.
			if (!bIsRunningDryRun && LocalizationSmartlingPrivate::FileAlreadyHasContents(Transfer.LocalFilePath, Response->GetContent()))
			{
				UE_LOGF(LogLocalizationSmartling, Verbose, "Downloaded '%ls' (%ls); '%ls' already matches it.", *Transfer.SmartlingFileUri, *Transfer.Culture, *Transfer.LocalFilePath);
				++Result.NumSucceeded;
				++Result.NumUnchanged;
				return;
			}

			// Known cost: every download of a target's batch is held in memory until it completes and is compared here, on
			// the game thread, as UAT also holds and compares them. Decided before the file is replaced.
			// TODO: stream the downloads, and compare them off the game thread.
			const bool bHoldsSameTranslations = LocalizationSmartlingPrivate::HoldsSameTranslations(Transfer.LocalFilePath, Response->GetContent());

			// A dry run writes beside the file held rather than over it, and the import reads that _dryrun file in its place
			const FString TargetFilePath = bIsRunningDryRun ? UE::Localization::FileUtil::GetDryRunPath(Transfer.LocalFilePath) : Transfer.LocalFilePath;

			// Written now and opened in revision control when the run finalizes, as UAT opens it, which this mimics: a run
			// that fails before then leaves it changed on disk, as under UAT.
			// The .po file is almost certainly read-only under revision control. It is cleared to write
			// and restored afterwards: a newly added file that stays read-only would fail the import
			// step that comes next, because adding a file to Perforce does not make it writable.
			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
			const bool bWasReadOnly = PlatformFile.FileExists(*TargetFilePath) && PlatformFile.IsReadOnly(*TargetFilePath);
			if (bWasReadOnly)
			{
				PlatformFile.SetReadOnly(*TargetFilePath, false);
			}

			// Written beside the file and moved over it once complete, so a write that fails part way leaves the file
			// held rather than a partial one
			const FString PartialDownloadPath = TargetFilePath + TEXT(".download");
			if (!FFileHelper::SaveArrayToFile(Response->GetContent(), *PartialDownloadPath)
				|| !IFileManager::Get().Move(*TargetFilePath, *PartialDownloadPath, /*bReplace*/true, /*bEvenIfReadOnly*/true))
			{
				// The partial download is deleted, as UAT deletes it, even when a move that replaced the file held failed part way
				// and left neither in place: mimicking UAT for now rather than doing better
				IFileManager::Get().Delete(*PartialDownloadPath, /*bRequireExists*/false, /*bEvenReadOnly*/true);
				UE_LOGFMT(LogLocalizationSmartling, Error, "Downloaded '{fileUri}' ({culture}) but could not write it to '{filePath}'.",
					("fileUri", Transfer.SmartlingFileUri),
					("culture", Transfer.Culture),
					("filePath", TargetFilePath),
					("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
				);
				++Result.NumFailed;
			}
			else
			{
				UE_LOGF(LogLocalizationSmartling, Display, "Downloaded '%ls' as '%ls' (%ls), %.2f KB.", *Transfer.SmartlingFileUri, *TargetFilePath, *Transfer.Culture, Response->GetContent().Num() / 1024.0);
				++Result.NumSucceeded;
				++(bHoldsSameTranslations ? Result.NumUnchanged : Result.NumChanged);
			}

			if (bWasReadOnly)
			{
				PlatformFile.SetReadOnly(*TargetFilePath, true);
			}
		});
	}

	const bool bBatchCompleted = Batch.Run();
	Result = *SharedResult;
	Result.bSucceeded = bBatchCompleted && Result.NumFailed == 0;

	UE_LOGF(LogLocalizationSmartling, Display, "Completed Smartling download for '%ls' in %.2f seconds: %d downloaded (%d changed, %d unchanged), %d absent, %d failed.",
		*Target.ProjectName, FPlatformTime::Seconds() - StartTime, Result.NumSucceeded, Result.NumChanged, Result.NumUnchanged, Result.NumSkipped, Result.NumFailed);

	return Result;
}

FVendorResult FSmartlingVendor::UploadProject(const FVendorTarget& Target, const FProjectImportExportInfo& ExportInfo)
{
	FVendorResult Result;
	Result.bReportsChanges = true;

	UE_LOGF(LogLocalizationSmartling, Display, "Starting Smartling upload for '%ls'.", *Target.ProjectName);
	const double StartTime = FPlatformTime::Seconds();

	if (!EnsureAuthenticated())
	{
		Result.bSucceeded = false;
		return Result;
	}

	// Only the native culture is uploaded. Translations are made in the Smartling dashboard, and sending
	// them back would overwrite the service's own record of them. A target without culture directories keeps one .po
	// for every culture, which is what is uploaded, as UAT uploads it.
	TArray<FFileTransfer> Transfers;
	Transfers.Add(MakeFileTransfer(Target, ExportInfo.NativeCulture, FString(), ExportInfo));
	for (const FString& Platform : ExportInfo.SplitPlatformNames)
	{
		Transfers.Add(MakeFileTransfer(Target, ExportInfo.NativeCulture, Platform, ExportInfo));
	}

	const TSharedRef<FVendorResult> SharedResult = MakeShared<FVendorResult>(Result);

	// As for downloads, a cancelled batch leaves this target incomplete and the run fails on the cancellation
	FHttpBatch Batch;
	Batch.SetRenewAuthorization([this]() { RenewAuthentication(); });
	Batch.SetShouldCancel(Context.ShouldCancel);
	for (const FFileTransfer& Transfer : Transfers)
	{
		if (!IFileManager::Get().FileExists(*Transfer.LocalFilePath))
		{
			// The export should have written it, so the target's sources did not all reach Smartling
			UE_LOGF(LogLocalizationSmartling, Display, "Unable to upload '%ls'. The file does not exist.", *Transfer.LocalFilePath);
			++SharedResult->NumMissing;
			continue;
		}

		// Read before asking whether it has anything to translate, so one that cannot be read is a failed upload, as UAT
		// counts it, rather than a header-only file nobody needs to hear about
		TArray<uint8> FileContents;
		if (!FFileHelper::LoadFileToArray(FileContents, *Transfer.LocalFilePath))
		{
			UE_LOGFMT(LogLocalizationSmartling, Error, "Could not read '{filePath}' to upload it.",
				("filePath", Transfer.LocalFilePath),
				("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
			);
			++SharedResult->NumFailed;
			continue;
		}

		if (!PortableObjectHasSourceStrings(Transfer.LocalFilePath))
		{
			UE_LOGF(LogLocalizationSmartling, Display, "Skipping upload of '%ls' (%ls). The PO file is header-only and has no translatable source strings.", *Transfer.LocalFilePath, *Transfer.Culture);
			++SharedResult->NumSkipped;
			continue;
		}

		// Assembled fresh on each attempt. The body is moved into the request when it is sent, so a
		// retry has to build its own - and rebuilding also re-applies the authorization header.
		auto MakeUploadRequest = [this, Transfer, FileContents]()
		{
		const FString Boundary = FString::Printf(TEXT("----LocalizationPipelineBoundary%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));

		TArray<uint8> Body;
		auto AppendString = [&Body](const FString& Value)
		{
			FTCHARToUTF8 Utf8(*Value);
			Body.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		};

		auto AppendFormField = [&AppendString, &Boundary](const FString& Name, const FString& Value)
		{
			AppendString(FString::Printf(TEXT("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\nContent-Type: application/json\r\n\r\n%s\r\n"), *Boundary, *Name, *Value));
		};

		AppendString(FString::Printf(TEXT("--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"%s\"\r\nContent-Type: application/octet-stream\r\n\r\n"), *Boundary, *Transfer.SmartlingFileUri));
		Body.Append(FileContents);
		AppendString(TEXT("\r\n"));

		AppendFormField(TEXT("fileUri"), Transfer.SmartlingFileUri);
		AppendFormField(TEXT("fileType"), TEXT("gettext"));

		// Smartling's string sharing is keyed on a namespace; its own guidance is to use the file path,
		// so that the same string in the same file is translated once across branches.
		AppendFormField(TEXT("smartling.namespace"), Transfer.SmartlingFilename);

		// Without this, every {0} and {PlayerName} in the source raises a warning a human has to clear.
		AppendFormField(TEXT("smartling.placeholder_format_custom"), TEXT("\\{([^}]+)\\}"));

		// Leave > < & " alone; escaping them makes Smartling read them as markup.
		AppendFormField(TEXT("smartling.entity_escaping"), TEXT("false"));

		AppendString(FString::Printf(TEXT("--%s--\r\n"), *Boundary));

		const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(FString::Printf(TEXT("%s/files-api/v2/projects/%s/file"), LocalizationSmartlingPrivate::ApiRoot, *Config.ProjectId));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), FString::Printf(TEXT("multipart/form-data; boundary=%s"), *Boundary));
		Request->SetContent(MoveTemp(Body));
		ApplyAuthorization(Request);

		return Request;
		};

		// What would be sent, without sending it. Built once here so a dry run reports the real size,
		// and so the assembly itself - which can fail - is exercised rather than skipped.
		const int32 BodySize = MakeUploadRequest()->GetContentLength();

		// Built in full, then not sent. An upload is the one thing here that changes the vendor's own
		// data, so a dry run stops at the last possible moment - after reading the file, checking it has
		// something to translate, and assembling the request, all of which can fail and is worth seeing.
		if (Context.bIsRunningDryRun)
		{
			UE_LOGF(LogLocalizationSmartling, Display, "Dry run: would upload '%ls' as '%ls' (%ls), %d bytes.", *Transfer.LocalFilePath, *Transfer.SmartlingFileUri, *Transfer.Culture, BodySize);
			++SharedResult->NumSkipped;
			continue;
		}

		UE_LOGF(LogLocalizationSmartling, Display, "Uploading '%ls' as '%ls' (%ls).", *Transfer.LocalFilePath, *Transfer.SmartlingFileUri, *Transfer.Culture);

		// Sent again only when refused (401), as UAT resends an upload: any other failure may have reached Smartling, and
		// sending it twice could find the file locked by the first
		Batch.Add(MoveTemp(MakeUploadRequest), [SharedResult, Transfer](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			FVendorResult& Result = *SharedResult;
			const int32 ResponseCode = LocalizationSmartlingPrivate::GetResponseCode(Response);
			if (!bConnectedSuccessfully || !EHttpResponseCodes::IsOk(ResponseCode))
			{
				UE_LOGFMT(LogLocalizationSmartling, Error, "Failed to upload '{filePath}' ({culture}). HTTP {responseCode}. {details}",
					("filePath", Transfer.LocalFilePath),
					("culture", Transfer.Culture),
					("responseCode", ResponseCode),
					("details", LocalizationSmartlingPrivate::DescribeRequestErrors(LocalizationSmartlingPrivate::GetResponseString(Response))),
					("id", LocalizationSmartlingPrivate::LocalizationLogIdentifier)
				);
				++Result.NumFailed;
				return;
			}

			UE_LOGF(LogLocalizationSmartling, Display, "Uploaded '%ls' (%ls).", *Transfer.LocalFilePath, *Transfer.Culture);
			++Result.NumSucceeded;
			++Result.NumChanged;
		}, FHttpBatch::ERetryPolicy::OnlyIfRefused);
	}

	const bool bBatchCompleted = Batch.Run();
	Result = *SharedResult;
	Result.bSucceeded = bBatchCompleted && Result.NumFailed == 0;

	UE_LOGF(LogLocalizationSmartling, Display, "Completed Smartling upload for '%ls' in %.2f seconds: %d uploaded, %d skipped, %d missing, %d failed.",
		*Target.ProjectName, FPlatformTime::Seconds() - StartTime, Result.NumSucceeded, Result.NumSkipped, Result.NumMissing, Result.NumFailed);

	return Result;
}

}
