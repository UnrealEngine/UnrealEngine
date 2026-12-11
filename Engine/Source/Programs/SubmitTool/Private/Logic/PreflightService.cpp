// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PreflightService.h"

#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformProcess.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Internationalization/Regex.h"
#include "JsonObjectConverter.h"
#include "PlatformHttp.h"
#include "Widgets/Docking/SDockTab.h"

#include "CommandLine/CmdLineParameters.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/ICredentialsService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Services/Interfaces/ISubmitToolExtensions.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Services/Interfaces/ITelemetryService.h"
#include "Logic/PresubmitHubClient.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "Parameters/SubmitToolParameters.h"
#include "SubmitToolCoreUtils.h"
#include "Utils/SubmitToolUtils.h"
#include "View/Widgets/PresubmitHubPicker.h"

namespace
{
	FString DescribeConnectionFailure(const FHttpRequestPtr& InRequest, const FHttpResponsePtr& InResponse)
	{
		const TCHAR* Reason = InRequest.IsValid() ? LexToString(InRequest->GetFailureReason()) : TEXT("unknown error");
		return InResponse.IsValid()
			? FString::Printf(TEXT("Could not connect to Horde (%s, HTTP %d)."), Reason, InResponse->GetResponseCode())
			: FString::Printf(TEXT("Could not connect to Horde (%s, no response)."), Reason);
	}
}

FPreflightService::FPreflightService(
	const FHordeParameters& InSettings,
	FModelInterface* InModelInterface,
	TWeakPtr<FSubmitToolServiceProvider> InServiceProvider)
	:
	Definition(InSettings),
	ServiceProvider(InServiceProvider),
	ModelInterface(InModelInterface),
	State(EPreflightServiceState::Idle),
	LastErrorMessage(TEXT(""))
{
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPreflightService::Tick));

	const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	const TSharedPtr<ITagService> TagService = Provider.IsValid() ? Provider->GetService<ITagService>() : nullptr;
	PreflightTag = TagService.IsValid() ? TagService->GetTagOfSubtype(TEXT("preflight")) : nullptr;
}

FPreflightService::~FPreflightService()
{
	FTSTicker::RemoveTicker(TickHandle);
	OnPreflightDataUpdated.Clear();
}

bool FPreflightService::Tick(float DeltaTime)
{
	switch(State)
	{
		//////////////////////////////////////////////////
		case EPreflightServiceState::Idle:
			// Do nothing, wait for someone to press the "Start" preflight button
			break;

		//////////////////////////////////////////////////
		case EPreflightServiceState::WaitingForShelf:
			// Advanced to StartPreflight by the EnsureShelfIsCurrent continuation registered in
			// RequestPreflight (delivered on the game thread), so there is nothing to poll for here.
			break;

		//////////////////////////////////////////////////
		case EPreflightServiceState::WaitingForSuggestion:
			// Left by the SuggestPreflights continuation in StartHubPreflight.
			break;

		//////////////////////////////////////////////////
		case EPreflightServiceState::StartPreflight:
			StartPreflight(TemplateId);
			TemplateId.Reset();
			break;

			//////////////////////////////////////////////////
		case EPreflightServiceState::Error:
			UE_LOGF(LogSubmitTool, Error, "Preflight: \"%ls\"", *LastErrorMessage);
			State = EPreflightServiceState::Idle;
			break;
	}

	return true;
}

TMap<FString, FStringFormatArg> FPreflightService::GetFormatParameters(const FString& InTemplate)
{
	RefreshStreamName();
	TMap<FString, FStringFormatArg> FormatMap =
	{
		{ TEXT("URL"), Definition.HordeServerAddress },
		{ TEXT("CLID"), ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLID()}
	};

	FormatMap.Add(TEXT("Stream"), StreamName);
	FormatMap.Add(TEXT("Template"), InTemplate);
	FormatMap.Add(TEXT("AdditionalTasks"), FString());
	FormatMap.Add(TEXT("QueryParams"), FString());

	return FormatMap;
}

void FPreflightService::RequestPreflight(const FString InTemplate)
{
	if(State == EPreflightServiceState::Idle)
	{
		if(!ServiceProvider.Pin()->GetService<ISTSourceControlService>()->GetClientStreams().IsEmpty())
		{
			TemplateId = InTemplate;
			UE_LOGF(LogSubmitTool, Log, "Preflight: Requesting...");
			
			TSharedPtr<IChangelistService> ChangelistService = ServiceProvider.Pin()->GetService<IChangelistService>();
			
			State = EPreflightServiceState::WaitingForShelf;
			ChangelistService->EnsureShelfIsCurrent([this](bool bShelfReady)
			{
				if (bShelfReady)
				{
					State = EPreflightServiceState::StartPreflight;
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Preflight: shelf was not made ready, cancelling request.");
					TemplateId.Reset();
					State = EPreflightServiceState::Idle;
				}
			});
		}
		else
		{
			UE_LOGF(LogSubmitTool, Error, "Couldn't retrieve stream name in this p4 client. Submit tool can't start a preflight, see previous errors.");
		}
	}
	else
	{
		// Do nothing, we're already busy trying to start a preflight
	}
}

void FPreflightService::QueueFetch(bool bRequeue, float InSeconds)
{
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, bRequeue](float DeltaTime) { FetchPreflightInfo(bRequeue); return false; }), InSeconds);
}

void FPreflightService::Requeue()
{
	float WaitTime = Definition.FetchPreflightEachSeconds;

	if(HordePreflights.IsValid())
	{
		for(const FPreflightData& PFData : HordePreflights->PreflightList)
		{
			if(PFData.CachedResults.State != EPreflightState::Completed)
			{
				WaitTime = Definition.FetchPreflightEachSecondsWhenInProgress;
				break;
			}
		}
	}

	for(const TPair<FString, FPreflightData>& Pair : UnlinkedHordePreflights)
	{
		if(Pair.Value.CachedResults.State != EPreflightState::Completed)
		{
			WaitTime = Definition.FetchPreflightEachSecondsWhenInProgress;
			break;
		}
	}

	QueueFetch(true, WaitTime);
}

bool FPreflightService::IsFetchingPreflightInfo() const
{
	// Either one outstanding means the data is still incomplete: the linked fetch starts a second
	// request per tag value it could not find.
	return ActiveUnlinkedRequests > 0
		|| (LinkedPFRequest.IsValid() && LinkedPFRequest->GetStatus() == EHttpRequestStatus::Processing);
}

void FPreflightService::FetchPreflightInfo(bool bRequeue, const FString& InOAuthToken)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPreflightService::FetchPreflightInfo);

	TSharedPtr<ICredentialsService> CredentialsService = ServiceProvider.Pin()->GetService<ICredentialsService>();
	if(Definition.HordeServerAddress.IsEmpty() || !CredentialsService->IsOIDCTokenEnabled() || FModelInterface::GetState() == ESubmitToolAppState::Finished)
	{
		bHordeInformationReady = true;
		return;
	}

	TSharedPtr<IChangelistService> ChangelistService = ServiceProvider.Pin()->GetService<IChangelistService>();

	// Don't bother with the default changelist
	if(ChangelistService->GetCLID() == TEXT("default") || ChangelistService->GetCLID().IsEmpty())
	{
		if(bRequeue)
		{
			QueueFetch(bRequeue, Definition.FetchPreflightEachSeconds);
		}

		bHordeInformationReady = true;
		return;
	}

	const FString& OIDCToken = CredentialsService->IsTokenReady() ? CredentialsService->GetToken() : InOAuthToken;

	if(!OIDCToken.IsEmpty())
	{
		if(!LinkedPFRequest.IsValid())
		{
			LinkedPFRequest = FHttpModule::Get().CreateRequest();

			FString FetchPreflightUrl = FString::Format(*Definition.FindPreflightURLFormat, GetFormatParameters());
			LinkedPFRequest->SetURL(FetchPreflightUrl);
			LinkedPFRequest->SetVerb(TEXT("GET"));
		}
		else if(LinkedPFRequest->GetStatus() == EHttpRequestStatus::Processing)
		{
			// The request in flight may be a one-off fetch that does not requeue, so the polling continues from here.
			if(bRequeue)
			{
				Requeue();
			}
			return;
		}

		// ensure the token is the most up to date
		LinkedPFRequest->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("bearer %s"), *OIDCToken));

		if(LinkedPFRequest->OnProcessRequestComplete().IsBound())
		{
			LinkedPFRequest->OnProcessRequestComplete().Unbind();
		}

		LinkedPFRequest->OnProcessRequestComplete().BindLambda([this, bRequeue, OIDCToken](FHttpRequestPtr Request, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
			{
				if(!bConnectedSuccessfully)
				{
					if(HttpResponse.IsValid())
					{
						UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error %d", HttpResponse->GetResponseCode());
						UE_LOGF(LogSubmitToolDebug, Warning, "Unable to connect to horde. Connection error\nResponse: %ls", *HttpResponse->GetContentAsString());
					}
					else
					{
						UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error, no response.");
					}

					HordeError = DescribeConnectionFailure(Request, HttpResponse);
					bHordeInformationReady = true;
					OnHordeConnectionFailed.Broadcast();
					return;
				}

				if(HttpResponse.IsValid())
				{
					//UE_LOGF(LogSubmitToolDebug, Verbose, "Fetch Preflight Response: %ls", *HttpResponse->GetContentAsString());
					if(EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
					{
						HordeError.Reset();
						TUniquePtr<FPreflightList> NewHordePreflights = MakeUnique<FPreflightList>();
						FJsonObjectConverter::JsonObjectStringToUStruct<FPreflightList>(FString::Printf(TEXT("{\"PreflightList\" : %s}"), *HttpResponse->GetContentAsString()), NewHordePreflights.Get());
						NewHordePreflights->Initialize();

						if(PreflightTag != nullptr && !Definition.FindSinglePreflightURLFormat.IsEmpty())
						{
							for(FString PreflightId : PreflightTag->GetValues())
							{
								if(PreflightId.Equals(TEXT("skip")) || PreflightId.Equals(TEXT("none")))
								{
									continue;
								}

								if(PreflightId.Contains(TEXT("/")))
								{
									int32 SlashIdx;
									PreflightId.FindLastChar(TCHAR('/'), SlashIdx);
									PreflightId = PreflightId.RightChop(SlashIdx + 1);
								}

								PreflightId.TrimStartAndEndInline();

								FRegexPattern Pattern = FRegexPattern(TEXT("(?:[0-9]|[a-f]){24}"), ERegexPatternFlags::CaseInsensitive);
								FRegexMatcher regex = FRegexMatcher(Pattern, PreflightId);
								bool match = regex.FindNext();
								if(match)
								{
									const FPreflightData* FoundData = NewHordePreflights->PreflightList.FindByPredicate([&PreflightId](const FPreflightData& InData) { return InData.ID == PreflightId; });
									if(FoundData == nullptr)
									{
										FetchUnlinkedPreflight(PreflightId, bRequeue, OIDCToken);
									}
								}
							}
						}

						if(!HordePreflights.IsValid() || *NewHordePreflights != *HordePreflights)
						{
							UE_LOGF(LogSubmitToolDebug, Verbose, "Newer Preflight information received");

							// Only log when there's a different number of preflights
							if(!HordePreflights.IsValid() || HordePreflights->PreflightList.Num() != NewHordePreflights->PreflightList.Num())
							{
								UE_LOGF(LogSubmitTool, Log, "Retrieved %d preflights for CL %ls", NewHordePreflights->PreflightList.Num(), *ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLID());
							}

							HordePreflights = MoveTemp(NewHordePreflights);

							if(PreflightTag != nullptr)
							{
								bool bCLDescriptionModified = false;

								if(HordePreflights->PreflightList.Num() != 0)
								{
									FString CurrentTagValue = PreflightTag->GetValuesText();
									
									if(!bStopAskingTagUpdate && !CurrentTagValue.Contains(HordePreflights->PreflightList[0].ID))
									{
										if (FSubmitToolUserPrefs::Get()->bAutoUpdatePreflight)
										{
											ModelInterface->SetTagValues(*PreflightTag, HordePreflights->PreflightList[0].ID);
											UE_LOGF(LogSubmitTool, Log, "Tag %ls has been updated with the latest associated preflight %lsjob/%ls", *PreflightTag->Definition.GetTagId(), *Definition.HordeServerAddress, *HordePreflights->PreflightList[0].ID)
											bCLDescriptionModified = true;
										}
										else
										{
											EDialogFactoryResult Result = EDialogFactoryResult::FirstButton;
											if (!CurrentTagValue.IsEmpty())
											{
												if (!FSlateApplication::IsInitialized() && !FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::RequestInput))
												{
													// Headless has no operator, and the null dialog accepts every prompt; keep the value the caller set.
													UE_LOGF(LogSubmitTool, Display, "Newer preflight %ls is available; headless run keeps tag %ls as '%ls'.", *HordePreflights->PreflightList[0].ID, *PreflightTag->Definition.GetTagId(), *CurrentTagValue);
													Result = EDialogFactoryResult::SecondButton;
												}
												else
												{
													Result = ShowUpdatePreflightTagDialog();
												}
											}

											if(Result == EDialogFactoryResult::FirstButton)
											{
												// Set the latest one as the tag value
												ModelInterface->SetTagValues(*PreflightTag, HordePreflights->PreflightList[0].ID);
												UE_LOGF(LogSubmitTool, Log, "Tag %ls has been updated with the latest associated preflight %lsjob/%ls", *PreflightTag->Definition.GetTagId(), *Definition.HordeServerAddress, *HordePreflights->PreflightList[0].ID)
												bCLDescriptionModified = true;
											}
											else
											{
												bStopAskingTagUpdate = true;
											}
										}

									}
								}

								if(bCLDescriptionModified)
								{
									ModelInterface->ValidateCLDescription();
								}
							}
						}
					}
					else
					{
						HordeError = FString::Printf(TEXT("Horde answered HTTP %d to the request for the changelist's preflights."), HttpResponse->GetResponseCode());
						UE_LOGF(LogSubmitTool, Warning, "Could not retrieve preflights, Http code %d.", HttpResponse->GetResponseCode());
						UE_LOGF(LogSubmitToolDebug, Error, "Fetch preflight failed. Response %ls", *HttpResponse->GetContentAsString());
					}
				}
				else
				{
					HordeError = TEXT("Horde sent no response to the request for the changelist's preflights.");
					UE_LOGF(LogSubmitTool, Warning, "Unable to fetch preflights. Failed unknown response");
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to fetch preflights. Failed unknown response");
				}

				if(ActiveUnlinkedRequests == 0)
				{
					bHordeInformationReady = true;
					if(OnPreflightDataUpdated.IsBound() && HordePreflights.IsValid())
					{
						OnPreflightDataUpdated.Broadcast(HordePreflights, UnlinkedHordePreflights);
					}

					if(bRequeue)
					{
						Requeue();
					}
				}
			});

		FTimespan TimeSinceLast = FDateTime::UtcNow() - LastRequest;
		if(bRequeue || TimeSinceLast.GetTotalSeconds() > 3)
		{
			LastRequest = FDateTime::UtcNow();
			UE_LOGF(LogSubmitToolDebug, Log, "Fetching preflights for CL %ls. URL: %ls", *ChangelistService->GetCLID(), *LinkedPFRequest->GetURL())
			LinkedPFRequest->ProcessRequest();
		}
	}
	else
	{
		CredentialsService->QueueWorkForToken([this, bRequeue](const FString& InToken)
			{
				if(!InToken.IsEmpty())
				{
					FetchPreflightInfo(bRequeue, InToken);
				}
				else
				{
					HordeError = TEXT("Could not obtain the Horde OAuth token, so Horde cannot be reached.");
					bHordeInformationReady = true;
					UE_LOGF(LogSubmitTool, Warning, "Couldn't obtain OAuth token login, communication with Horde is not possible.");
					OnHordeConnectionFailed.Broadcast();
				}
			});
	}
}

void FPreflightService::FetchUnlinkedPreflight(const FString& InPreflightId, bool bRequeue, const FString& InOAuthToken)
{
	if(InOAuthToken.IsEmpty())
	{
		bHordeInformationReady = true;
		return;
	}

	FHttpRequestPtr& UnlinkedPFRequest = UnlinkedPFRequests.FindOrAdd(InPreflightId);

	if(!UnlinkedPFRequest.IsValid())
	{
		UnlinkedPFRequest = FHttpModule::Get().CreateRequest();

		FStringFormatNamedArguments ReplaceStringArgs = GetFormatParameters();
		ReplaceStringArgs.Add(TEXT("PreflightId"), InPreflightId);


		FString FetchPreflightUrl = FString::Format(*Definition.FindSinglePreflightURLFormat, ReplaceStringArgs);
		UnlinkedPFRequest->SetURL(FetchPreflightUrl);
		UnlinkedPFRequest->SetVerb(TEXT("GET"));
	}
	else if(UnlinkedPFRequest->GetStatus() == EHttpRequestStatus::Processing)
	{
		// if it's still Processing, do not try to request again.
		return;
	}

	UnlinkedPFRequest->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("bearer %s"), *InOAuthToken));

	if(UnlinkedPFRequest->OnProcessRequestComplete().IsBound())
	{
		UnlinkedPFRequest->OnProcessRequestComplete().Unbind();
	}

	ActiveUnlinkedRequests++;
	UnlinkedPFRequest->OnProcessRequestComplete().BindLambda([this, bRequeue, InOAuthToken, InPreflightId](FHttpRequestPtr Request, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
		{
			ActiveUnlinkedRequests--;
			if(!bConnectedSuccessfully)
			{
				if(HttpResponse.IsValid())
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error %d", HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to connect to horde. Connection error\nResponse: %ls", *HttpResponse->GetContentAsString());
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error, no response.");
				}

				HordeError = DescribeConnectionFailure(Request, HttpResponse);
				if (ActiveUnlinkedRequests == 0)
				{
					bHordeInformationReady = true;
				}
				OnHordeConnectionFailed.Broadcast();
				return;
			}

			if(HttpResponse.IsValid())
			{
				UE_LOGF(LogSubmitToolDebug, Verbose, "Fetch Single Preflight Response: %ls", *HttpResponse->GetContentAsString());
				if(EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
				{
					FPreflightData ReceivedPreflightInfo;
					FJsonObjectConverter::JsonObjectStringToUStruct<FPreflightData>(*HttpResponse->GetContentAsString(), &ReceivedPreflightInfo);
					ReceivedPreflightInfo.RecalculateCachedResults();

					if(!UnlinkedHordePreflights.Contains(InPreflightId) || UnlinkedHordePreflights[InPreflightId] != ReceivedPreflightInfo)
					{
						UE_LOGF(LogSubmitToolDebug, Verbose, "Newer %ls Preflight information received", *InPreflightId);

						// Only log when the preflight is new
						if(!UnlinkedHordePreflights.Contains(InPreflightId))
						{
							UE_LOGF(LogSubmitTool, Log, "Retrieved information from preflight %ls", *InPreflightId);
							UnlinkedHordePreflights.Add(InPreflightId, ReceivedPreflightInfo);
						}
						else
						{
							UnlinkedHordePreflights[InPreflightId] = MoveTemp(ReceivedPreflightInfo);
						}

					}
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Could not retrieve preflights, Http code %d.", HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitToolDebug, Error, "Fetch preflight failed. Response %ls", *HttpResponse->GetContentAsString());
				}
			}
			else
			{
				UE_LOGF(LogSubmitTool, Warning, "Unable to fetch preflights. Failed unknown response");
				UE_LOGF(LogSubmitToolDebug, Warning, "Unable to fetch preflights. Failed unknown response");
			}

			if(ActiveUnlinkedRequests == 0)
			{
				bHordeInformationReady = true;
				if(OnPreflightDataUpdated.IsBound())
				{
					OnPreflightDataUpdated.Broadcast(HordePreflights, UnlinkedHordePreflights);
				}

				if(bRequeue)
				{
					Requeue();
				}
			}
		});

	UnlinkedPFRequest->ProcessRequest();
}

FString FPreflightService::GetStartPreflightUrl()
{
	if (TopHubPick.IsSet() && SuggestedForCommit == GetHubCommitId() && !TopHubPick->LaunchUrl.IsEmpty()
		&& !ServiceProvider.Pin()->GetService<IChangelistService>()->GetShelvedFilesInCL().IsEmpty())
	{
		return MakeHubLaunchUrl(TopHubPick.GetValue());
	}

	return ServiceProvider.Pin()->GetService<IChangelistService>()->GetShelvedFilesInCL().IsEmpty() ? FString() : FString::Format(*Definition.StartPreflightURLFormat, GetStartPreflightFormat(FString()));
}

TMap<FString, FStringFormatArg> FPreflightService::GetStartPreflightFormat(const FString& InTemplateId)
{
	TMap<FString, FStringFormatArg> FormatMap = GetFormatParameters(InTemplateId);

	if (InTemplateId.IsEmpty())
	{
		FPreflightTemplateDefinition Template;
		if (SelectPreflightTemplate(Template))
		{
			FormatMap[TEXT("Template")] = Template.Template;
			FormatMap[TEXT("AdditionalTasks")] = GetAdditionalTasksString(Template);
			FormatMap[TEXT("QueryParams")] = GetQueryParamsString(Template);
		}
		else
		{
			FormatMap[TEXT("Template")] = Definition.DefaultPreflightTemplate;
		}
	}

	return FormatMap;
}

void FPreflightService::StartPreflight(const FString& InTemplateId)
{
	const TArray<FSCFileRef>& ShelvedFiles = ServiceProvider.Pin()->GetService<IChangelistService>()->GetShelvedFilesInCL();

	if (ShelvedFiles.IsEmpty())
	{
		LastErrorMessage = TEXT("Shelve is empty or it couldn't be retrieved from p4, can't request preflight");
		State = EPreflightServiceState::Error;
		return;
	}

	// A template the caller named is not the hub's to change.
	if (InTemplateId.IsEmpty() && IsPresubmitHubEnabled())
	{
		StartHubPreflight();
		return;
	}

	StartConfiguredPreflight(InTemplateId);
}

void FPreflightService::StartConfiguredPreflight(const FString& InTemplateId, const FString& InQueryParams, const FString& InLaunchUrl)
{
	TMap<FString, FStringFormatArg> FormatMap = GetStartPreflightFormat(InTemplateId);
	if (!InQueryParams.IsEmpty())
	{
		FormatMap.Add(TEXT("QueryParams"), InQueryParams);
	}

	const FString StartPreflightUrl = InLaunchUrl.IsEmpty() ? FString::Format(*Definition.StartPreflightURLFormat, FormatMap) : InLaunchUrl;

	// If for some reason, our preflight settings are missing, this will be empty, let's not popup a browser with nothing in it
	if(!StartPreflightUrl.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Log, "Preflight: Starting preflight with URL: \"%ls\"", *StartPreflightUrl);

		if (TSharedPtr<ITelemetryService> TelemetryService = ServiceProvider.Pin()->GetService<ITelemetryService>())
		{
			TelemetryService->CustomEvent(TEXT("SubmitTool.PreflightLaunched"), MakeAnalyticsEventAttributeArray(
				TEXT("PreflightURL"), StartPreflightUrl,
				TEXT("Template"), FString::Format(TEXT("{Template}"), FormatMap),
				TEXT("Stream"), StreamName
			));
		}

		FPlatformProcess::LaunchURL(*StartPreflightUrl, nullptr, nullptr);
		State = EPreflightServiceState::Idle;

		// Do a Fetch in 5, 10 and 30 s to try and capture the triggered preflight
		QueueFetch(false, 5.f);
		QueueFetch(false, 10.f);
		QueueFetch(false, 30.f);
	}
	else
	{
		LastErrorMessage = TEXT("Missing INI preflight settings");
		State = EPreflightServiceState::Error;
	}
}

bool FPreflightService::IsPresubmitHubEnabled() const
{
	return !Definition.PresubmitHubSuggestURLFormat.IsEmpty() && !Definition.HordeServerAddress.IsEmpty();
}

FString FPreflightService::GetHubCommitId() const
{
	const FString CommitId = ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLID();
	return CommitId == TEXT("default") ? FString() : CommitId;
}

void FPreflightService::WithHordeToken(TFunction<void(const FString&)> InWork)
{
	const TSharedPtr<ICredentialsService> CredentialsService = ServiceProvider.Pin()->GetService<ICredentialsService>();
	if (!CredentialsService.IsValid() || !CredentialsService->IsOIDCTokenEnabled())
	{
		InWork(FString());
	}
	else if (CredentialsService->IsTokenReady())
	{
		InWork(CredentialsService->GetToken());
	}
	else
	{
		CredentialsService->QueueWorkForToken(MoveTemp(InWork));
	}
}

void FPreflightService::SuggestPreflights(FOnPresubmitHubSuggestions InOnSuggestions)
{
	const FString CommitId = GetHubCommitId();
	if (!IsPresubmitHubEnabled() || CommitId.IsEmpty())
	{
		InOnSuggestions({}, TEXT("Presubmit Hub is not configured, or the changelist has no number yet."));
		return;
	}

	TMap<FString, FStringFormatArg> FormatMap = GetFormatParameters();
	const FString Url = FString::Format(*Definition.PresubmitHubSuggestURLFormat, FormatMap);
	WithHordeToken([Url, OnSuggestions = MoveTemp(InOnSuggestions)](const FString& InToken)
		{
			if (InToken.IsEmpty())
			{
				OnSuggestions({}, TEXT("There is no Horde token to call Presubmit Hub with."));
				return;
			}

			FPresubmitHubClient::Suggest(Url, InToken, OnSuggestions);
		});
}

FString FPreflightService::MakeHubLaunchUrl(const FPresubmitHubPick& InPick) const
{
	// The hub's own link carries the template and options it chose, so it is opened as given.
	if (InPick.LaunchUrl.StartsWith(TEXT("/")))
	{
		return Definition.HordeServerAddress.LeftChop(Definition.HordeServerAddress.EndsWith(TEXT("/")) ? 1 : 0) + InPick.LaunchUrl;
	}

	return InPick.LaunchUrl;
}

void FPreflightService::PrefetchSuggestedPreflight()
{
	const FString CommitId = GetHubCommitId();
	if (bSuggestionPending || CommitId.IsEmpty() || SuggestedForCommit == CommitId || !IsPresubmitHubEnabled())
	{
		return;
	}

	bSuggestionPending = true;
	SuggestedForCommit = CommitId;
	TopHubPick.Reset();

	SuggestPreflights([this](const TArray<FPresubmitHubPick>& InPicks, const FString& InError)
		{
			bSuggestionPending = false;
			if (InError.IsEmpty())
			{
				TopHubPick = InPicks[0];
			}
			else
			{
				UE_LOGF(LogSubmitTool, Warning, "Preflight: %ls The start link uses the configured templates instead.", *InError);
			}
		});
}

void FPreflightService::StartHubPreflight()
{
	State = EPreflightServiceState::WaitingForSuggestion;
	SuggestPreflights([this](const TArray<FPresubmitHubPick>& InPicks, const FString& InError)
		{
			// One event per start; the hub keeps its own telemetry on what it suggested
			const auto SendOutcome = [this, &InPicks](const TCHAR* InOutcome, const FPresubmitHubPick* InChosen)
			{
				if (TSharedPtr<ITelemetryService> TelemetryService = ServiceProvider.Pin()->GetService<ITelemetryService>())
				{
					TelemetryService->CustomEvent(TEXT("SubmitTool.PreflightHubSuggestion"), MakeAnalyticsEventAttributeArray(
						TEXT("Outcome"), FString(InOutcome),
						TEXT("PickCount"), InPicks.Num(),
						TEXT("Template"), InChosen != nullptr ? InChosen->Template : FString(),
						TEXT("ChosenRank"), InChosen != nullptr ? InChosen->Rank : 0,
						TEXT("Source"), InChosen != nullptr ? InChosen->Source : FString(),
						TEXT("Stream"), StreamName
					));
				}
			};

			if (!InError.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Warning, "Preflight: %ls Using the configured templates instead.", *InError);
				SendOutcome(TEXT("Fallback"), nullptr);
				StartConfiguredPreflight(FString());
				return;
			}

			const int32 ChosenIndex = ChoosePick(InPicks);
			if (ChosenIndex == FPresubmitHubPicker::OtherTemplate)
			{
				// None of the suggestions fit: Horde's page opens on the default template, which the user can change there
				SendOutcome(TEXT("OtherTemplate"), nullptr);
				StartConfiguredPreflight(Definition.DefaultPreflightTemplate);
				return;
			}

			const FPresubmitHubPick* Chosen = InPicks.IsValidIndex(ChosenIndex) ? &InPicks[ChosenIndex] : nullptr;
			if (Chosen == nullptr)
			{
				UE_LOGF(LogSubmitTool, Log, "Preflight: No suggested preflight was chosen, nothing was started.");
				SendOutcome(TEXT("Cancelled"), nullptr);
				State = EPreflightServiceState::Idle;
				return;
			}

			SendOutcome(TEXT("Chosen"), Chosen);

			StartConfiguredPreflight(Chosen->Template, FPresubmitHubClient::MakeQueryParams(*Chosen), MakeHubLaunchUrl(*Chosen));
		});
}

int32 FPreflightService::ChoosePick(const TArray<FPresubmitHubPick>& InPicks) const
{
	constexpr int32 MaxPicks = 3;
	const int32 PickCount = FMath::Min(InPicks.Num(), MaxPicks);

	// Without a window nobody can choose, so the best suggestion stands.
	if (!FSlateApplication::IsInitialized())
	{
		return 0;
	}

	if (ModelInterface->GetMainTab().IsValid() && ModelInterface->GetMainTab().Pin()->GetParentWindow().IsValid())
	{
		ModelInterface->GetMainTab().Pin()->GetParentWindow()->DrawAttention(FWindowDrawAttentionParameters());
	}

	const TSharedPtr<IChangelistService> ChangelistService = ServiceProvider.Pin()->GetService<IChangelistService>();
	FPresubmitHubPicker::FHeader Header;
	Header.Title = FString::Printf(TEXT("%ls %ls"), *ChangelistService->GetUserFacingIdLabel().ToString(), *ChangelistService->GetUserFacingId());
	Header.Stream = StreamName;
	Header.Description = ChangelistService->GetCLDescription();
	Header.ShelvedFileCount = ChangelistService->GetShelvedFilesInCL().Num();
	const TSharedPtr<SDockTab> MainTab = ModelInterface->GetMainTab().Pin();
	return FPresubmitHubPicker::ShowModal(Header, TArray<FPresubmitHubPick>(InPicks.GetData(), PickCount), MainTab.IsValid() ? MainTab->GetParentWindow() : TSharedPtr<SWindow>());
}

TArray<const FPreflightData*> FPreflightService::GetTaggedPreflights() const
{
	TArray<const FPreflightData*> FoundPreflights;
	if (PreflightTag == nullptr)
	{
		return FoundPreflights;
	}

	const TArray<FString>& PreflightValues = PreflightTag->GetValues();

	for (FString PreflightId : PreflightValues)
	{
		if (PreflightId.Contains(TEXT("/")))
		{
			int32 SlashIdx;
			PreflightId.FindLastChar(TCHAR('/'), SlashIdx);
			PreflightId = PreflightId.RightChop(SlashIdx + 1);
		}
		PreflightId.TrimStartAndEndInline();

		FRegexPattern Pattern = FRegexPattern(TEXT("(?:[0-9]|[a-f]){24}"), ERegexPatternFlags::CaseInsensitive);
		FRegexMatcher regex = FRegexMatcher(Pattern, PreflightId);
		if (regex.FindNext())
		{
			const FPreflightData* FoundData = nullptr;
			if (HordePreflights.IsValid())
			{
				FoundData = HordePreflights->PreflightList.FindByPredicate([&PreflightId](const FPreflightData& InData) { return InData.ID == PreflightId; });
				// Look into the linked preflights and if we don't find it check the unlinked preflights
				if (FoundData != nullptr)
				{
					FoundPreflights.Add(FoundData);
				}
			}

			if(FoundData == nullptr)
			{
				FoundData = UnlinkedHordePreflights.Find(PreflightId);
				if (FoundData)
				{
					FoundPreflights.Add(FoundData);
				}
			}
		}
	}

	return FoundPreflights;
}

FString FPreflightService::GetNewestTaggedPreflightId() const
{
	const FPreflightData* Newest = nullptr;
	for (const FPreflightData* PreflightData : GetTaggedPreflights())
	{
		if (Newest == nullptr || PreflightData->CreateTime > Newest->CreateTime)
		{
			Newest = PreflightData;
		}
	}

	return Newest != nullptr ? Newest->ID : FString();
}

const TArray<FSCFileRef>& FPreflightService::GetFilesToMatch(bool bCheckShelveInstead) const
{
	TSharedPtr<IChangelistService> ChangelistService = ServiceProvider.Pin()->GetService<IChangelistService>();
	return bCheckShelveInstead ? ChangelistService->GetShelvedFilesInCL() : ChangelistService->GetFilesInCL();
}

bool FPreflightService::SelectPreflightTemplate(FPreflightTemplateDefinition& OutTemplate, bool bCheckShelveInstead) const
{
	const TArray<FSCFileRef>& FilesInCl = GetFilesToMatch(bCheckShelveInstead);

	if (ServiceProvider.Pin()->HasService<ISubmitToolExtensions>())
	{
		TOptional<FPreflightTemplateDefinition> Result = ServiceProvider.Pin()->GetService<ISubmitToolExtensions>()->SelectPreflightTemplate(FilesInCl, ServiceProvider.Pin(), Definition);
		if (Result.IsSet())
		{
			OutTemplate = Result.GetValue();
			return true;
		}
	}

	// First match wins: definitions are ordered lightest to heaviest in the ini
	for(const FPreflightTemplateDefinition& Def : Definition.Definitions)
	{
		if (FSubmitToolCoreUtils::AnyFileMatchesRegexPath(Def.RegexPath, StreamName, FilesInCl))
		{
			OutTemplate = Def;
			return true;
		}
	}

	return false;
}

TArray<const FPreflightTemplateDefinition*> FPreflightService::GetRequiredPreflightTemplates(bool bCheckShelveInstead) const
{
	TArray<const FPreflightTemplateDefinition*> RequiredTemplates;

	const TArray<FSCFileRef>& FilesInCl = GetFilesToMatch(bCheckShelveInstead);

	// Read straight from the ini definitions rather than through ISubmitToolExtensions: the extension hook picks a
	// single template to launch, which cannot express "these N definitions all have to be covered".
	for (const FPreflightTemplateDefinition& Def : Definition.Definitions)
	{
		if (!Def.bIsRequired || Def.Template.IsEmpty())
		{
			continue;
		}

		if (FSubmitToolCoreUtils::AnyFileMatchesRegexPath(Def.RegexPath, StreamName, FilesInCl))
		{
			RequiredTemplates.Add(&Def);
		}
	}

	return RequiredTemplates;
}

TMap<FString, bool> FPreflightService::GetRequiredPreflightSteps(bool bCheckShelveInstead) const
{
	TMap<FString, bool> RequiredSteps;

	const TArray<FSCFileRef>& FilesInCl = GetFilesToMatch(bCheckShelveInstead);

	for (const FPreflightStepRequirement& Requirement : Definition.RequireStepsInPreflight)
	{
		if (Requirement.Steps.IsEmpty() || !FSubmitToolCoreUtils::AnyFileMatchesRegexPath(Requirement.RegexPath, StreamName, FilesInCl))
		{
			continue;
		}

		for (const FString& Step : Requirement.Steps)
		{
			if (!Step.IsEmpty())
			{
				// Requiring success also requires presence, so several rules naming one step collapse to the strictest
				RequiredSteps.FindOrAdd(Step) |= Requirement.bRequireSuccess;
			}
		}
	}

	return RequiredSteps;
}

FString FPreflightService::GetAdditionalTasksString(const FPreflightTemplateDefinition& InTemplate, bool bCheckShelveInstead) const
{
	TStringBuilder<256> AdditionalTaskStrBuilder;
	const FString BaseString = TEXT("&id-additional-tasks.");
	const FString EndString = TEXT("=true");

	const TArray<FSCFileRef>& FilesInCl = GetFilesToMatch(bCheckShelveInstead);
	for(const FPreflightAdditionalTask& AdditionalTask : InTemplate.AdditionalTasks)
	{
		if (FSubmitToolCoreUtils::AnyFileMatchesRegexPath(AdditionalTask.RegexPath, StreamName, FilesInCl))
		{
			AdditionalTaskStrBuilder.Append(BaseString);
			AdditionalTaskStrBuilder.Append(AdditionalTask.TaskId);
			AdditionalTaskStrBuilder.Append(EndString);
		}
	}

	return AdditionalTaskStrBuilder.ToString();
}

FString FPreflightService::GetQueryParamsString(const FPreflightTemplateDefinition& InTemplate, bool bCheckShelveInstead) const
{
	TStringBuilder<256> QueryParamsStrBuilder;

	const TArray<FSCFileRef>& FilesInCl = GetFilesToMatch(bCheckShelveInstead);

	for (const FPreflightQueryParam& QueryParam : InTemplate.QueryParams)
	{
		// An empty RegexPath means the parameter is unconditional
		const bool bApplyParameter = QueryParam.RegexPath.IsEmpty()
			|| FSubmitToolCoreUtils::AnyFileMatchesRegexPath(QueryParam.RegexPath, StreamName, FilesInCl);

		if (bApplyParameter)
		{
			QueryParamsStrBuilder.Append(TEXT("&"));
			QueryParamsStrBuilder.Append(QueryParam.Key);
			if (!QueryParam.Value.IsEmpty())
			{
				QueryParamsStrBuilder.Append(TEXT("="));
				QueryParamsStrBuilder.Append(FPlatformHttp::UrlEncode(QueryParam.Value));
			}
		}
	}

	return QueryParamsStrBuilder.ToString();
}



void FPreflightService::RefreshStreamName()
{
	TSharedPtr<ISTSourceControlService> SCCService = ServiceProvider.Pin()->GetService<ISTSourceControlService>();
	StreamName = SCCService->GetP4StreamName();

	const TArray<FSCFileRef>& ShelvedFiles = ServiceProvider.Pin()->GetService<IChangelistService>()->GetShelvedFilesInCL();

	if (ShelvedFiles.Num() != 0)
	{
		FString CommonPath = ShelvedFiles[0]->GetDepotPath();
		const FString& LastPath = ShelvedFiles.Last()->GetDepotPath();

		for (size_t i = 0; i < FMath::Min(CommonPath.Len(), LastPath.Len()); ++i)
		{
			if (CommonPath[i] != LastPath[i])
			{
				CommonPath = CommonPath.Left(i);
				break;
			}
		}

		if (!CommonPath.Equals(TEXT("//")))
		{
			int32 NextSlash = CommonPath.Find(TEXT("/"), ESearchCase::IgnoreCase, ESearchDir::FromStart, 2);
			if (NextSlash > 2)
			{
				const FString Depot = CommonPath.Mid(2, NextSlash - 2);
				int32 StreamDepth = SCCService->GetDepotStreamDepth(Depot);

				for (int32 i = 0; i < StreamDepth; ++i)
				{
					NextSlash = CommonPath.Find(TEXT("/"), ESearchCase::IgnoreCase, ESearchDir::FromStart, NextSlash + 1);
				}

				if (NextSlash != -1)
				{
					const FSCCStream* FoundStream = SCCService->GetSCCStream(CommonPath.Left(NextSlash));

					if (FoundStream != nullptr)
					{
						StreamName = FoundStream->Name;
					}
				}
			}
		}
	}
}

EDialogFactoryResult FPreflightService::ShowUpdatePreflightTagDialog() const
{
	if(ModelInterface->GetMainTab().IsValid() && ModelInterface->GetMainTab().Pin()->GetParentWindow().IsValid())
	{
		ModelInterface->GetMainTab().Pin()->GetParentWindow()->DrawAttention(FWindowDrawAttentionParameters());
	}

	const FText TextTitle = FText::FromString(FString::Printf(TEXT("Preflight CL %s: Newer preflight available"), *ServiceProvider.Pin()->GetService<IChangelistService>()->GetCLID()));
	const FText TextDescription = FText::FromString(FString::Printf(TEXT("There is a newer preflight for this changelist:\n<a id=\"browser\" style=\"Hyperlink\" href=\"%sjob/%s\">%s - %s</>\n\nDo you want to update the #preflight tag?"), *Definition.HordeServerAddress, *HordePreflights->PreflightList[0].ID, *HordePreflights->PreflightList[0].Name, *HordePreflights->PreflightList[0].ID));

	// Headless -request-input has no checkbox; the dialog service answers from -answers-file or reports the question.
	const TSharedPtr<SWidget> Checkbox = FSlateApplication::IsInitialized() ? FSubmitToolUtils::BuildUserPrefCheckboxUI(FSubmitToolUserPrefs::Get()->bAutoUpdatePreflight, FText::FromString(TEXT("Always update, Don't ask again"))) : TSharedPtr<SWidget>();
	return ServiceProvider.Pin()->GetService<IDialogService>()->ShowDialog(TextTitle, TextDescription, TArray<FString>{ TEXT("Update Tag Value"), TEXT("Cancel") }, Checkbox);
}
