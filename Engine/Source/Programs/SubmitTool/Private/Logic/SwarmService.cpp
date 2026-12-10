// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SwarmService.h"

#include "Interfaces/IHttpResponse.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Serialization/JsonSerializer.h"
#include "JsonObjectConverter.h"

#include "Logging/SubmitToolLog.h"

FSwarmService::FSwarmService(TWeakPtr<FSubmitToolServiceProvider> InServiceProvider) :
	ServiceProvider(InServiceProvider)
{
	const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	const TSharedPtr<ISTSourceControlService> SourceControlService = Provider.IsValid() ? Provider->GetService<ISTSourceControlService>() : nullptr;
	if (!SourceControlService.IsValid())
	{
		UE_LOGF(LogSubmitTool, Error, "Swarm: no source control service registered, the Swarm URL cannot be resolved.");
		return;
	}

	GetSwarmURLTask = SourceControlService->RunCommand(TEXT("property"), { "-l", "-n", "P4.Swarm.URL" });
	SourceControlService->GetUsersAndGroups(FOnUsersAndGroupsGet::FDelegate::CreateLambda([this](TArray<TSharedPtr<FUserData>>& InUsers, TArray<TSharedPtr<FString>>& InGroups) {
		Users = &InUsers;
		Groups = &InGroups;
	}));
}

void FSwarmService::FetchReview(const OnGetReviewComplete& OnComplete)
{
	FString Changelist = ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLID();

	if (Changelist.IsEmpty())
	{
		// There is no changelist to have a review, so the state is as known as it will get.
		bReviewFetchCompleted = true;
		OnComplete.ExecuteIfBound(Review, TEXT("No changelist to fetch a review for."));
		return;
	}

	bReviewFetchCompleted = false;

	if(FetchSwarmRequest.IsValid())
	{
		FetchSwarmRequest->CancelRequest();
	}

	// Kept as a member so callers can see that a re-fetch is in flight and hold off on offering to create a review.
	FetchSwarmRequest = FHttpModule::Get().CreateRequest();
	FetchSwarmRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json; charset=utf-8"));
	FetchSwarmRequest->SetHeader(TEXT("Authorization"), *ServiceProvider.Pin()->GetService<ISTSourceControlService>()->GetAuthTicket().ToString());

	FetchSwarmRequest->SetURL(FString::Format(TEXT("{0}?change={1}&max={2}"),
		{
			ReviewsURL(),
			Changelist, // get the review for a specific CL
			1 // we only want a single review.
		}));
	FetchSwarmRequest->SetVerb(TEXT("GET"));

	FetchSwarmRequest->OnProcessRequestComplete().BindLambda([OnComplete, this](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			if (!bConnectedSuccessfully || !Response.IsValid())
			{
				OnComplete.ExecuteIfBound(Review, TEXT("Connection Failed"));
				return;
			}

			//UE_LOGF(LogSubmitToolDebug, Log, "Fetch review Response: %ls", *Response->GetContentAsString());

			if(EHttpResponseCodes::IsOk(Response->GetResponseCode()))
			{
				FSwarmReviewCollection ReviewCollection;
				if(FJsonObjectConverter::JsonObjectStringToUStruct<FSwarmReviewCollection>(Response->GetContentAsString(), &ReviewCollection, 0, 0))
				{
					// Only where Swarm listed the reviews, so an empty list reads as "none".
					bReviewFetchCompleted = true;

					if(ReviewCollection.Reviews.Num() > 0)
					{
						Review = MakeUnique<FSwarmReview>(ReviewCollection.Reviews[0]);
						OnComplete.ExecuteIfBound(Review, {});
					}
					else
					{
						// Intentional: a swarm review cannot be deleted, so an empty result is not proof it is gone.
						OnComplete.ExecuteIfBound(Review, TEXT("No available reviews."));
					}
				}
				else
				{
					OnComplete.ExecuteIfBound(Review, TEXT("Could not parse the response json."));
				}
			}
			else
			{
				UE_LOGF(LogSubmitTool, Error, "Could not communicate with swarm due to error %d.\n%ls", Response->GetResponseCode(), *Response->GetContentAsString());
				OnComplete.ExecuteIfBound(Review, FString::Printf(TEXT("Error code %d."), Response->GetResponseCode()));
			}
		});

	if (!FetchSwarmRequest->ProcessRequest())
	{
		UE_LOGF(LogSubmitTool, Error, "Could not send the swarm review request for CL %ls", *Changelist);
	}
}

void FSwarmService::CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete)
{
	FString Changelist = ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLID();

	if (Changelist.IsEmpty())
	{
		OnComplete.ExecuteIfBound(false, FString());
		return;
	}

	if(CreateSwarmRequest.IsValid())
	{
		CreateSwarmRequest->CancelRequest();
	}

	CreateSwarmRequest = FHttpModule::Get().CreateRequest();
	CreateSwarmRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json; charset=utf-8"));
	CreateSwarmRequest->SetHeader(TEXT("Authorization"), *ServiceProvider.Pin()->GetService<ISTSourceControlService>()->GetAuthTicket().ToString());

	CreateSwarmRequest->SetURL(ReviewsURL());
	CreateSwarmRequest->SetVerb(TEXT("POST"));

	TSharedRef<FJsonObject> RequestJson = MakeShared<FJsonObject>();
	RequestJson->SetNumberField(TEXT("change"), FCString::Atoi(*Changelist));

	TArray<TSharedPtr<FJsonValue>> ReviewersObject;
	TArray<TSharedPtr<FJsonValue>> GroupsObject;

	for (const FString& value : InReviewers)
	{
		if (Users != nullptr)
		{
			TSharedPtr<FUserData>* FoundUser = Users->FindByPredicate([value = value.TrimChar(TCHAR('@'))](TSharedPtr<FUserData>& InUserData) { return InUserData->Username == value; });
			if (FoundUser != nullptr)
			{
				ReviewersObject.Add(MakeShared<FJsonValueString>((*FoundUser)->Username));
				continue;
			}
		}

		if (Groups != nullptr)
		{
			TSharedPtr<FString>* FoundGroup = Groups->FindByPredicate([value = value.TrimChar(TCHAR('@'))](TSharedPtr<FString>& InGroupData) { return *InGroupData == value; });
			if (FoundGroup != nullptr)
			{
				TSharedPtr<FJsonObject> GroupObject = MakeShared<FJsonObject>();
				GroupObject->SetStringField(TEXT("name"), *(*FoundGroup));
				GroupsObject.Add(MakeShared<FJsonValueObject>(GroupObject));
			}
		}
	}

	if (!ReviewersObject.IsEmpty())
	{
		RequestJson->SetArrayField(TEXT("reviewers"), ReviewersObject);
	}

	if(!GroupsObject.IsEmpty())
	{
		RequestJson->SetArrayField(TEXT("reviewerGroups"), GroupsObject);
	}

	RequestJson->SetStringField(TEXT("description"), ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLDescription());

	FString BodyString;
	TSharedRef<TJsonWriter<TCHAR>> JsonWriter = TJsonWriterFactory<>::Create(&BodyString);
	FJsonSerializer::Serialize(RequestJson, JsonWriter);
	UE_LOGF(LogSubmitToolDebug, Log, "Create Swarm request body:\n%ls", *BodyString);
	CreateSwarmRequest->SetContentAsString(BodyString);

	CreateSwarmRequest->OnProcessRequestComplete().BindLambda([OnComplete, this](FHttpRequestPtr Request, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
		{
			if(!bConnectedSuccessfully)
			{
				if(HttpResponse.IsValid())
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to create swarm review. Connection error %d - %ls.", HttpResponse->GetResponseCode(), *EHttpResponseCodes::GetDescription(static_cast<EHttpResponseCodes::Type>(HttpResponse->GetResponseCode())).ToString());
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to create swarm review. Connection error\nResponse: %ls", *HttpResponse->GetContentAsString());
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to create swarm review. Connection error, no response.");
				}
				OnComplete.ExecuteIfBound(false, FString());
				return;
			}
			if(HttpResponse.IsValid())
			{
				UE_LOGF(LogSubmitToolDebug, Log, "Create review Response: %ls", *HttpResponse->GetContentAsString());
				if(EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
				{
					TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(HttpResponse->GetContentAsString());
					TSharedPtr<FJsonObject> JsonObj;
					if(!FJsonSerializer::Deserialize(Reader, JsonObj))
					{
						UE_LOGF(LogSubmitTool, Error, "Unable to deserialize swarm create response, a review may have been created");
						OnComplete.ExecuteIfBound(false, FString());
						return;
					}

					const TSharedPtr<FJsonObject>* ReviewField = nullptr;
					if(!JsonObj->TryGetObjectField(TEXT("review"), ReviewField) || !ReviewField->IsValid())
					{
						UE_LOGF(LogSubmitTool, Error, "Swarm create response carried no review object, a review may have been created");
						OnComplete.ExecuteIfBound(false, FString());
						return;
					}

					// Ahead of the conversion below: a review object with no id still converts, leaving Id at its
					// default, and GetCurrentReviewUrl would then build a URL from that.
					FString ReviewId;
					if(!(*ReviewField)->TryGetStringField(TEXT("id"), ReviewId))
					{
						UE_LOGF(LogSubmitTool, Error, "Swarm create response carried no review id, a review may have been created");
						OnComplete.ExecuteIfBound(false, FString());
						return;
					}

					FSwarmReview ReviewObj;
					if (FJsonObjectConverter::JsonObjectToUStruct<FSwarmReview>(ReviewField->ToSharedRef(), &ReviewObj))
					{
						Review = MakeUnique<FSwarmReview>(ReviewObj);
						bReviewFetchCompleted = true;
					}

					// Intentional: the review exists and the URL is valid, only the local copy is missing.
					OnComplete.ExecuteIfBound(true, BuildReviewURL(ReviewId));
				}
				else
				{
					FString SwarmError;
					TSharedRef<TJsonReader<TCHAR>> ErrorReader = TJsonReaderFactory<TCHAR>::Create(HttpResponse->GetContentAsString());
					TSharedPtr<FJsonObject> ErrorJson;
					if (FJsonSerializer::Deserialize(ErrorReader, ErrorJson) && ErrorJson.IsValid())
					{
						ErrorJson->TryGetStringField(TEXT("error"), SwarmError);
					}

					UE_LOGF(LogSubmitTool, Error, "Could not create a swarm review due to error %d - %ls. Swarm reported: '%ls'", HttpResponse->GetResponseCode(), *EHttpResponseCodes::GetDescription(static_cast<EHttpResponseCodes::Type>(HttpResponse->GetResponseCode())).ToString(), SwarmError.IsEmpty() ? TEXT("<no message in response>") : *SwarmError);

					// A #review keyword in the description makes Swarm create the review itself when the CL is shelved or submitted, so a rejected create is often a review we don't know about yet; look once more before giving up.
					FetchReview(OnGetReviewComplete::CreateLambda([OnComplete, this](const TUniquePtr<FSwarmReview>& InReview, const FString& InErrorMessage)
						{
							FString ReviewURL;
							if (InReview.IsValid() && GetCurrentReviewUrl(ReviewURL))
							{
								UE_LOGF(LogSubmitTool, Log, "Found an existing swarm review for this changelist, using review %d instead of creating one", InReview->Id);
								OnComplete.ExecuteIfBound(true, ReviewURL);
							}
							else
							{
								OnComplete.ExecuteIfBound(false, FString());
							}
						}));
				}
			}
			else
			{
				UE_LOGF(LogSubmitTool, Warning, "Unable to create swarm review. Failed with unknown connection error");
				OnComplete.ExecuteIfBound(false, FString());
			}
		});

	UE_LOGF(LogSubmitToolP4, Log, "Creating swarm review");
	CreateSwarmRequest->ProcessRequest();
}


void FSwarmService::UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription)
{
	if (!Review.IsValid())
	{
		UE_LOGF(LogSubmitTool, Warning, "Tried to update swarm review but Swarm API is not available or there is no review for this CL");
		OnComplete.ExecuteIfBound(false);
		return;
	}

	if(UpdateSwarmRequest.IsValid())
	{
		UpdateSwarmRequest->CancelRequest();
	}

	UpdateSwarmRequest = FHttpModule::Get().CreateRequest();
	UpdateSwarmRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json; charset=utf-8"));
	UpdateSwarmRequest->SetHeader(TEXT("Authorization"), *ServiceProvider.Pin()->GetService<ISTSourceControlService>()->GetAuthTicket().ToString());

	FString URL = ReviewsURL() / FString::FromInt(Review->Id);
	UpdateSwarmRequest->SetURL(URL);
	UpdateSwarmRequest->SetVerb(TEXT("PATCH"));

	TSharedRef<FJsonObject> RequestJson = MakeShared<FJsonObject>();
	RequestJson->SetStringField(TEXT("description"), InDescription);

	FString BodyString;
	TSharedRef<TJsonWriter<TCHAR>> JsonWriter = TJsonWriterFactory<>::Create(&BodyString);
	FJsonSerializer::Serialize(RequestJson, JsonWriter);
	UE_LOGF(LogSubmitToolDebug, Log, "Update Swarm request body:\n%ls", *BodyString);
	UpdateSwarmRequest->SetContentAsString(BodyString);

	UpdateSwarmRequest->OnProcessRequestComplete().BindLambda([OnComplete, this](FHttpRequestPtr Request, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
		{
			if(!bConnectedSuccessfully || !HttpResponse.IsValid())
			{
				if(HttpResponse.IsValid())
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to update swarm review. Connection error %d - %ls.", HttpResponse->GetResponseCode(), *EHttpResponseCodes::GetDescription(static_cast<EHttpResponseCodes::Type>(HttpResponse->GetResponseCode())).ToString());
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to update swarm review. Connection error %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to update swarm review. Connection error, no response.");
				}

				OnComplete.ExecuteIfBound(false);
				return;
			}
			else
			{
				UE_LOGF(LogSubmitToolDebug, Log, "Update review response: %ls", *HttpResponse->GetContentAsString());
				if(EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
				{
					UE_LOGF(LogSubmitTool, Log, "Swarm description updated successfully");
					OnComplete.ExecuteIfBound(true);
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Could not update swarm description due to error %d - %ls.", HttpResponse->GetResponseCode(), *EHttpResponseCodes::GetDescription(static_cast<EHttpResponseCodes::Type>(HttpResponse->GetResponseCode())).ToString());
					OnComplete.ExecuteIfBound(false);
				}
			}
		});

	UE_LOGF(LogSubmitToolP4, Log, "Updating swarm review description");
	UpdateSwarmRequest->ProcessRequest();

}

FString FSwarmService::ReviewsURL()
{
	if (GetSwarmURLTask.IsValid())
	{
		TSharedRef<FSCCommand> Cmd = GetSwarmURLTask.GetResult();
		if (Cmd->bSuccess && Cmd->Values.Num() > 0)
		{
			if (const FString* Value = Cmd->Values[0].Find(TEXT("value")))
			{
				SwarmURL = *Value;
			}
		}
		GetSwarmURLTask = {};
	}
	return SwarmURL.IsEmpty() ? FString{} : SwarmURL / TEXT("api/v9/reviews");
}

const TArray<FString> FSwarmService::GetUsersInSwarmTag() const
{
	TArray<FString> Reviewers;
	
	for (const FTag* Tag : ServiceProvider.Pin()->GetService<ITagService>()->GetTagsArray())
	{
		if (Tag->Definition.InputSubType.Equals(TEXT("Swarm"), ESearchCase::IgnoreCase))
		{
			return Tag->GetValues();
		}
	}
	return TArray<FString>();
}
