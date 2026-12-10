// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresubmitHubClient.h"

#include "Dom/JsonObject.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "PlatformHttp.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "Logging/SubmitToolLog.h"

namespace
{
	FString DescribeFailure(const FHttpRequestPtr& InRequest, const FHttpResponsePtr& InResponse)
	{
		if (!InResponse.IsValid())
		{
			return FString::Printf(TEXT("%s, no response"), InRequest.IsValid() ? LexToString(InRequest->GetFailureReason()) : TEXT("no request"));
		}

		// The hub reports why in {"message": "..."}, which is worth more than the status code alone.
		TSharedPtr<FJsonObject> Body;
		FString Message;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InResponse->GetContentAsString()), Body) && Body.IsValid())
		{
			Body->TryGetStringField(TEXT("message"), Message);
		}

		return Message.IsEmpty()
			? FString::Printf(TEXT("HTTP %d"), InResponse->GetResponseCode())
			: FString::Printf(TEXT("HTTP %d: %s"), InResponse->GetResponseCode(), *Message);
	}

}

void FPresubmitHubClient::Suggest(const FString& InUrl, const FString& InToken, FOnSuggested InOnDone)
{
	FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(InUrl);
	Request->SetVerb(TEXT("GET"));
	// A stalled hub must not hold up the start; the caller falls back to the configured templates on failure
	Request->SetTimeout(15.f);
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("bearer %s"), *InToken));
	Request->OnProcessRequestComplete().BindLambda([InOnDone = MoveTemp(InOnDone)](FHttpRequestPtr InRequest, FHttpResponsePtr InResponse, bool bConnected)
		{
			TArray<FPresubmitHubPick> Picks;
			FString Error;
			if (!bConnected || !InResponse.IsValid() || !EHttpResponseCodes::IsOk(InResponse->GetResponseCode()))
			{
				Error = FString::Printf(TEXT("Presubmit Hub did not answer the suggestion request (%s)."), *DescribeFailure(InRequest, InResponse));
			}
			else
			{
				ParseSuggestions(InResponse->GetContentAsString(), Picks, Error);
			}

			InOnDone(Picks, Error);
		});
	Request->ProcessRequest();
}

bool FPresubmitHubClient::ParseSuggestions(const FString& InJson, TArray<FPresubmitHubPick>& OutPicks, FString& OutError)
{
	OutPicks.Reset();

	TSharedPtr<FJsonValue> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InJson), Root) || !Root.IsValid())
	{
		OutError = TEXT("Presubmit Hub sent a suggestion that is not JSON.");
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* PickValues = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* DetailValues = nullptr;
	if (Root->Type == EJson::Array)
	{
		PickValues = &Root->AsArray();
	}
	else if (Root->Type == EJson::Object)
	{
		const TSharedPtr<FJsonObject>& RootObject = Root->AsObject();

		// With explain=true the hub answers a problem it can describe as a 200 holding {"problem": {code, message}}.
		const TSharedPtr<FJsonObject>* Problem = nullptr;
		if (RootObject->TryGetObjectField(TEXT("problem"), Problem))
		{
			FString Code;
			FString Message;
			(*Problem)->TryGetStringField(TEXT("code"), Code);
			(*Problem)->TryGetStringField(TEXT("message"), Message);
			OutError = FString::Printf(TEXT("Presubmit Hub cannot suggest for this changelist (%s: %s)."), *Code, *Message);
			return false;
		}

		const TArray<TSharedPtr<FJsonValue>>* Found = nullptr;
		if (RootObject->TryGetArrayField(TEXT("dialog"), Found))
		{
			PickValues = Found;
		}

		const TSharedPtr<FJsonObject>* SuggestionObject = nullptr;
		if (RootObject->TryGetObjectField(TEXT("suggestion"), SuggestionObject))
		{
			(*SuggestionObject)->TryGetArrayField(TEXT("picks"), DetailValues);
		}
	}

	if (PickValues == nullptr)
	{
		OutError = TEXT("Presubmit Hub's suggestion holds no list of picks.");
		return false;
	}

	for (const TSharedPtr<FJsonValue>& PickValue : *PickValues)
	{
		const TSharedPtr<FJsonObject>* PickObject = nullptr;
		FPresubmitHubPick Pick;
		if (!PickValue.IsValid() || !PickValue->TryGetObject(PickObject) || !(*PickObject)->TryGetStringField(TEXT("template"), Pick.Template) || Pick.Template.IsEmpty())
		{
			continue;
		}

		(*PickObject)->TryGetNumberField(TEXT("rank"), Pick.Rank);
		(*PickObject)->TryGetStringField(TEXT("name"), Pick.Name);
		(*PickObject)->TryGetStringField(TEXT("confidence"), Pick.Confidence);
		(*PickObject)->TryGetStringField(TEXT("reason"), Pick.Reason);
		(*PickObject)->TryGetStringField(TEXT("launchUrl"), Pick.LaunchUrl);
		(*PickObject)->TryGetStringField(TEXT("source"), Pick.Source);
		(*PickObject)->TryGetStringArrayField(TEXT("changes"), Pick.Changes);

		const TSharedPtr<FJsonObject>* ParameterObject = nullptr;
		if ((*PickObject)->TryGetObjectField(TEXT("parameters"), ParameterObject))
		{
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Parameter : (*ParameterObject)->Values)
			{
				FString Value;
				if (Parameter.Value.IsValid() && Parameter.Value->TryGetString(Value))
				{
					Pick.Parameters.Add(FString(*Parameter.Key), Value);
				}
			}
		}

		// The full detail repeats each dialog pick with the evidence and the SubmitTool rule behind it.
		if (DetailValues != nullptr)
		{
			for (const TSharedPtr<FJsonValue>& DetailValue : *DetailValues)
			{
				const TSharedPtr<FJsonObject>* DetailObject = nullptr;
				FString DetailTemplate;
				if (!DetailValue.IsValid() || !DetailValue->TryGetObject(DetailObject) || !(*DetailObject)->TryGetStringField(TEXT("template"), DetailTemplate) || DetailTemplate != Pick.Template)
				{
					continue;
				}

				const TSharedPtr<FJsonObject>* Evidence = nullptr;
				if ((*DetailObject)->TryGetObjectField(TEXT("evidence"), Evidence))
				{
					(*Evidence)->TryGetStringField(TEXT("signal"), Pick.Signal);
					(*Evidence)->TryGetNumberField(TEXT("lift"), Pick.Lift);
					(*Evidence)->TryGetNumberField(TEXT("n"), Pick.SimilarShelves);
					(*Evidence)->TryGetNumberField(TEXT("k"), Pick.RanShelves);
					(*Evidence)->TryGetNumberField(TEXT("failed"), Pick.FailedShelves);
					(*Evidence)->TryGetStringField(TEXT("strength"), Pick.EvidenceStrength);
					(*Evidence)->TryGetBoolField(TEXT("counted"), Pick.bCounted);
					(*Evidence)->TryGetNumberField(TEXT("base"), Pick.BaseRate);
					(*Evidence)->TryGetNumberField(TEXT("score"), Pick.Score);
				}

				// SubmitTool's own pick is shown against how much the counts agree with it, not by its evidence score.
				const TSharedPtr<FJsonObject>* Agreement = nullptr;
				if ((*DetailObject)->TryGetObjectField(TEXT("agreement"), Agreement))
				{
					(*Agreement)->TryGetStringField(TEXT("level"), Pick.AgreementLevel);
					if (Pick.Rank == 1)
					{
						(*Agreement)->TryGetNumberField(TEXT("rate"), Pick.Score);
						(*Agreement)->TryGetNumberField(TEXT("base"), Pick.BaseRate);
					}
				}

				// The dialog entries carry no link, only the full detail does
				if (Pick.LaunchUrl.IsEmpty())
				{
					(*DetailObject)->TryGetStringField(TEXT("launchUrl"), Pick.LaunchUrl);
				}

				Pick.bHasDetail = true;

				const TSharedPtr<FJsonObject>* SubmitToolRule = nullptr;
				if ((*DetailObject)->TryGetObjectField(TEXT("submittool"), SubmitToolRule))
				{
					(*SubmitToolRule)->TryGetNumberField(TEXT("nMatched"), Pick.MatchedFileCount);
				}

				break;
			}
		}

		OutPicks.Add(MoveTemp(Pick));
	}

	// Without a rank on every pick the hub's own order stands.
	if (!OutPicks.ContainsByPredicate([](const FPresubmitHubPick& Pick) { return Pick.Rank <= 0; }))
	{
		OutPicks.StableSort([](const FPresubmitHubPick& A, const FPresubmitHubPick& B) { return A.Rank < B.Rank; });
	}

	if (OutPicks.IsEmpty())
	{
		OutError = TEXT("Presubmit Hub has no preflight to suggest for this changelist.");
		return false;
	}

	OutError.Reset();
	return true;
}

FString FPresubmitHubClient::MakeQueryParams(const FPresubmitHubPick& InPick)
{
	TStringBuilder<256> Query;
	for (const TPair<FString, FString>& Parameter : InPick.Parameters)
	{
		Query.Append(TEXT("&id-"));
		Query.Append(Parameter.Key);
		Query.Append(TEXT("="));
		Query.Append(FPlatformHttp::UrlEncode(Parameter.Value));
	}

	return Query.ToString();
}
