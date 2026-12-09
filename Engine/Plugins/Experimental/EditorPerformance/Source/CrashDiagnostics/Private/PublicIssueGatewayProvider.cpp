// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PublicIssueGatewayProvider.h"

#include "CrashDiagnosticsLog.h"
#include "HttpRetrySystem.h"
#include "Columns/TedsCrashColumns.h"
#include "Dom/JsonObject.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "PublicIssueGatewayProvider"

namespace UE::Editor::CrashDiagnostics::Private
{
	static constexpr const TCHAR* PublicIssuesEndpointURL = TEXT("https://public-issue-gateway.crash-reporter.afbf.live.use1a.on.epicgames.com/v1/crashes/{crashGuid}/public-issues");
	/** Ends with a slash, so that a different host which starts with the same name does not match */
	static constexpr const TCHAR* TrustedURLPrefix = TEXT("https://issues.unrealengine.com/");
	static constexpr uint32 PublicIssuesRetryLimit = 3;
	static constexpr double PublicIssuesRetryTimeoutSeconds = 120.0;

	static TOptional<TArray<FEditorCrashKnownIssue>> ParsePublicIssuesResponse(const FString& ResponseContent, const FText& TypeDisplayName, FName ProviderName)
	{
		TSharedPtr<FJsonObject> ResponseObject;
		const TArray<TSharedPtr<FJsonValue>>* IssueValues = nullptr;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ResponseContent), ResponseObject)
			|| !ResponseObject.IsValid()
			|| !ResponseObject->TryGetArrayField(TEXT("issues"), IssueValues))
		{
			return {};
		}

		TArray<FEditorCrashKnownIssue> Issues;
		for (const TSharedPtr<FJsonValue>& IssueValue : *IssueValues)
		{
			const TSharedPtr<FJsonObject>* IssueObject = nullptr;
			FEditorCrashKnownIssue Issue { .TypeDisplayName = TypeDisplayName, .ProviderName = ProviderName };
			if (IssueValue->TryGetObject(IssueObject)
				&& (*IssueObject)->TryGetStringField(TEXT("key"), Issue.Title)
				&& (*IssueObject)->TryGetStringField(TEXT("url"), Issue.URL))
			{
				Issues.Add(MoveTemp(Issue));
			}
			else
			{
				UE_LOGF(LogCrashDiagnostics, Warning, "Public issues response holds an issue with no key or url string field");
			}
		}
		return Issues;
	}
}


namespace UE::Editor::CrashDiagnostics
{

FPublicIssueGatewayProvider::~FPublicIssueGatewayProvider()
{
	const TArray<FHttpRequestRef> Requests = MoveTemp(PendingRequests);
	for (const FHttpRequestRef& Request : Requests)
	{
		// The completion callback uses this provider, so it runs now as a failed query, and not after the destructor
		Request->OnProcessRequestComplete().ExecuteIfBound(Request, nullptr, /*bConnectedSuccessfully=*/ false);
		Request->OnProcessRequestComplete().Unbind();
		Request->CancelRequest();
	}
}

void FPublicIssueGatewayProvider::QueryKnownIssues(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow, FOnQueryComplete OnComplete)
{
	using namespace UE::Editor::CrashDiagnostics::Private;

	const FEditorCrashGUIDColumn* CrashColumn = DataStorage.GetColumn<FEditorCrashGUIDColumn>(CrashRow);
	if (!CrashColumn)
	{
		OnComplete({});
		return;
	}

	if (!RetryManager)
	{
		RetryManager = MakeShared<FHttpRetrySystem::FManager>(
			FHttpRetrySystem::FRetryLimitCountSetting(PublicIssuesRetryLimit),
			FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(PublicIssuesRetryTimeoutSeconds));
	}

	const TSharedRef<FHttpRetrySystem::FRequest> Request = RetryManager->CreateRequest(
		FHttpRetrySystem::FRetryLimitCountSetting(),
		FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(),
		FHttpRetrySystem::FRetryResponseCodes({ EHttpResponseCodes::TooManyRequests /*429*/ , EHttpResponseCodes::ServiceUnavail /*503*/ }));

	const FStringFormatNamedArguments Args {
		{ TEXT("crashGuid"), CrashColumn->CrashGUID }
	};
	Request->SetURL(FString::Format(PublicIssuesEndpointURL, Args));
	Request->SetVerb(TEXT("GET"));

	Request->OnProcessRequestComplete().BindLambda(
		[this, CrashGUID = CrashColumn->CrashGUID, OnComplete = MoveTemp(OnComplete)]
		(FHttpRequestPtr FinishedRequest, FHttpResponsePtr Response, bool bProcessedSuccessfully)
		{
			PendingRequests.Remove(FinishedRequest.ToSharedRef());

			const int32 ResponseCode = (bProcessedSuccessfully && Response.IsValid()) ? Response->GetResponseCode() : 0;
			TOptional<TArray<FEditorCrashKnownIssue>> Issues;
			switch (ResponseCode)
			{
			case EHttpResponseCodes::Ok:
				Issues = ParsePublicIssuesResponse(Response->GetContentAsString(), LOCTEXT("PublicIssueLinkType", "Public Issue"), GetProviderName());
				break;
			// The service has no record of the crash yet
			case EHttpResponseCodes::NotFound:
				Issues = TArray<FEditorCrashKnownIssue>();
				break;
			default:
				break;
			}

			if (!Issues.IsSet())
			{
				UE_LOGF(LogCrashDiagnostics, Log, "Public issues query failed for crash %ls, response %d: %ls",
					*CrashGUID,
					ResponseCode,
					Response.IsValid() ? *Response->GetContentAsString() : TEXT(""));
			}
			OnComplete(MoveTemp(Issues));
		});

	PendingRequests.Add(Request);
	Request->ProcessRequest();
}

FName FPublicIssueGatewayProvider::GetProviderName() const
{
	static const FName ProviderName("PublicIssueGateway");
	return ProviderName;
}

bool FPublicIssueGatewayProvider::IsTrustedURL(const FString& URL) const
{
	return URL.StartsWith(Private::TrustedURLPrefix);
}

}

#undef LOCTEXT_NAMESPACE
