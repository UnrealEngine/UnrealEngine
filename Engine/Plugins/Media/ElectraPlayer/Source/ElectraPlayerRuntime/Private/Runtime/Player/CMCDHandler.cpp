// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CMCDHandler.h"
#include "Core/MediaThreads.h"
#include "Player/PlayerSessionServices.h"
#include "Player/AdaptiveStreamingPlayerABR.h"
#include "ElectraPlayerMisc.h"
#include "PlayerPlatform.h"
#include "HTTP/HTTPManager.h"

#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"



namespace Electra
{
static TAutoConsoleVariable<int32> CVarElectraCMCDMetrics(
	TEXT("Electra.CMCDMetrics"),
	1,
	TEXT("Controls CMCD metrics.\n")
	TEXT(" 0: disable all CMCD metrics; 1: use default settings; 2: always enable CMCD v1 metrics; 3: always enable CMCD v2 metrics"),
	ECVF_Default);


// Standard config only enables playlist provided parameters.
static const TCHAR* const StandardCMCDConfig = TEXT("{\"cmcd\":[]}");

// Default values are: `headers` mode, `request` type, all keys enabled, version `1` and playlist parameters to be applied.
// Values that are default do not need to be included in this config.
static const TCHAR* const DefaultEnabledCMCDv1Config = TEXT("{\"cmcd\":[{}]}");
static const TCHAR* const DefaultEnabledCMCDv2Config = TEXT("{\"cmcd\":[{\"v\":2}]}");



FCMCDHandler::FCMCDHandler(IPlayerSessionServices* InPlayerSessionServices)
	: PlayerSessionServices(InPlayerSessionServices)
{
}

FCMCDHandler::~FCMCDHandler()
{
	double Now = FPlatformTime::Seconds();
	ReportElementsLock.Lock();
	for(auto& Req : ReportElements)
	{
		if (Req->Type != FReportElement::EType::Event || !Req->Vars.EventData.IsValid())
		{
			continue;
		}
		// Force one last periodic event for the report elements that have periodic events enabled.
		Req->Handle(this, Now, true);
		// Event targets are now orphaned, meaning they are no longer
		// handled periodically.
		Req->Vars.EventData->SetOrphaned();
		// Send final report.
		if (!Req->Vars.EventData->IsDisabled() && !Req->Vars.EventData->IsSendInProgress())
		{
			Req->Vars.EventData->SendReport();
		}
	}
	ReportElementsLock.Unlock();
}

bool FCMCDHandler::IsEnabled()
{
	return bInitOk && StreamingFormat != EStreamingFormat::Undefined && !ReportElements.IsEmpty();
}

void FCMCDHandler::PeriodicHandle()
{
	HandleInternal(false);
}

void FCMCDHandler::HandleInternal(bool bFinalReport)
{
	if (!IsEnabled())
	{
		return;
	}
	double Now = FPlatformTime::Seconds();

	ReportElementsLock.Lock();
	for(auto& Req : ReportElements)
	{
		Req->Handle(this, Now, bFinalReport);
	}
	ReportElementsLock.Unlock();
}

void FCMCDHandler::Initialize(const FString& InContentID, const FString& InSessionID, const FString& InConfiguration)
{
	FString Configuration(InConfiguration);

	ContentID = InContentID;
	SessionID = InSessionID;
	PlatformID = Electra::Platform::GetPlatformID();

	int32 CMCDMetrics = CVarElectraCMCDMetrics.GetValueOnAnyThread();
	// Disable CMCD entirely?
	if (CMCDMetrics == 0)
	{
		UE_LOGF(LogElectraPlayer, Verbose, "CMCD is disabled by CVar");
		bInitOk = false;
		return;
	}

	// If the configuration is empty or cannot be parsed as a JSON then CMCD will be disabled for this session.
	if (Configuration.IsEmpty())
	{
		// Using default CMCD means to look for playlist provided parameters only.
		if (CMCDMetrics == 1)
		{
			Configuration = FString(StandardCMCDConfig);
			UE_LOGF(LogElectraPlayer, Verbose, "CMCD configuration to happen through playlist");
		}
		// Always enabling CMCD without a supplied configuration means we are using an internal catch-all config.
		else if (CMCDMetrics == 2 || CMCDMetrics == 3)
		{
			Configuration = FString(CMCDMetrics == 2 ? DefaultEnabledCMCDv1Config : DefaultEnabledCMCDv2Config);
			UE_LOGF(LogElectraPlayer, Verbose, "CMCD v%d configured by CVar", CMCDMetrics-1);
		}
	}
	else
	{
		UE_LOGF(LogElectraPlayer, Verbose, "CMCD configuration provided externally");
	}
	bInitOk = InitializeInternal(EInitFrom::GlobalConfig, Configuration);
}

bool FCMCDHandler::InitializeInternal(EInitFrom InInitFrom, const FString& InConfiguration)
{
#define MAPKEY(K) { TEXT(#K), EKeys::k_##K }
	TMap<FString, EKeys> AllV1Keys { MAPKEY(br), MAPKEY(bl), MAPKEY(bs), MAPKEY(d), MAPKEY(cid), MAPKEY(dl), MAPKEY(mtp),MAPKEY(nor), MAPKEY(nrr),
									   MAPKEY(ot), MAPKEY(pr), MAPKEY(rtp), MAPKEY(sf), MAPKEY(sid), MAPKEY(st), MAPKEY(su), MAPKEY(tb), MAPKEY(v) };

	TMap<FString, EKeys> AllV2Keys { MAPKEY(ab), MAPKEY(bg), MAPKEY(bsa), MAPKEY(bsd), MAPKEY(bsda), MAPKEY(cen), MAPKEY(cmsdd), MAPKEY(cmsds),
										MAPKEY(cs), MAPKEY(dfa), MAPKEY(e), MAPKEY(ec), MAPKEY(h), MAPKEY(lab), MAPKEY(lb), MAPKEY(ltc),
										MAPKEY(msd), MAPKEY(nr), MAPKEY(pb), MAPKEY(pt), MAPKEY(rc), MAPKEY(smrt), MAPKEY(sn), MAPKEY(sta),
										MAPKEY(tab), MAPKEY(tbl), MAPKEY(tpb), MAPKEY(ts), MAPKEY(ttfb), MAPKEY(ttfbb), MAPKEY(ttlb), MAPKEY(url) };
#undef MAPKEY
#define MAPEVENT(K) { TEXT(#K), EEvents::k_##K }

	TMap<FString, EEvents> AllEvents { MAPEVENT(abs), MAPEVENT(abe), MAPEVENT(ae), MAPEVENT(as), MAPEVENT(b), MAPEVENT(bc), MAPEVENT(c), MAPEVENT(ce), MAPEVENT(e),
										MAPEVENT(h), MAPEVENT(m), MAPEVENT(pc), MAPEVENT(pe), MAPEVENT(pr), MAPEVENT(ps), MAPEVENT(rr), MAPEVENT(sk), MAPEVENT(t), MAPEVENT(um) };
#undef MAPEVENT

	double Now = FPlatformTime::Seconds();
	TSharedPtr<FJsonObject> Config;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(InConfiguration);
	if (!FJsonSerializer::Deserialize(Reader, Config))
	{
		if (InInitFrom == EInitFrom::GlobalConfig)
		{
			PlayerSessionServices->PostLog(Facility::EFacility::Player, IInfoLog::ELevel::Warning, TEXT("Failed to parse CMCD configuration, handler will be deactivated."));
		}
		else
		{
			PlayerSessionServices->PostLog(Facility::EFacility::Player, IInfoLog::ELevel::Warning, TEXT("Failed to parse CMCD configuration, changes will not be applied."));
		}
		return false;
	}
	// Does the configuration provide the content or session ID?
	if (InInitFrom == EInitFrom::GlobalConfig)
	{
		FString CfgContentID;
		if (Config->TryGetStringField(Key_ContentId(), CfgContentID))
		{
			ContentID = CfgContentID;
		}
		FString CfgSessionID;
		if (Config->TryGetStringField(Key_SessionId(), CfgSessionID))
		{
			SessionID = CfgSessionID;
		}
		if (ContentID.IsEmpty() || SessionID.IsEmpty())
		{
			PlayerSessionServices->PostLog(Facility::EFacility::Player, IInfoLog::ELevel::Warning, TEXT("Missing content or session ID, handler will be deactivated."));
			return false;
		}

		// See if there is a key defining the name to use for the custom platform identifier.
		if (!(Config->TryGetStringField(TEXT("platformKey"), PlatformKey)))
		{
			PlatformKey = TEXT("com.epicgames.platform-id");
		}
		// Likewise for the bandwidth limit reason.
		if (!(Config->TryGetStringField(TEXT("limitreasonKey"), LimitReasonKey)))
		{
			LimitReasonKey = TEXT("com.epicgames.limit-reason");
		}

		// Does the config allow or prohibit the use of parameters conveyed in the playlist?
		bool bAllowPlaylistParams = false;
		if (Config->TryGetBoolField(TEXT("applyPlaylistParams"), bAllowPlaylistParams))
		{
			bApplyPlaylistParams = bAllowPlaylistParams;
		}
		// See if there is a key we may get user data from the playlist for CMCD configuration.
		if (!Config->TryGetStringField(TEXT("importFromPlaylistKey"), PlaylistParamImportKey))
		{
			PlaylistParamImportKey = TEXT("EPIC-CMCD");
		}
	}

	// Get the `cmcd` array, if it exists. The configuration might also come in later from the playlist.
	const TArray<TSharedPtr<FJsonValue>>* CMCDArray = nullptr;
	if ((Config->TryGetArrayField(Key_CmcdArray(), CMCDArray) && CMCDArray))
	{
		auto GetVar = [](const TSharedPtr<FJsonObject>& InObj, FStringView InName, EJson InType) -> TSharedPtr<FJsonValue>
		{
			return InObj->HasField(InName) ? InObj->GetField(InName, InType) : nullptr;
		};

		// Iterate it
		TArray<TSharedPtr<FReportElement, ESPMode::ThreadSafe>> NewReportElements;
		for(auto& It : *CMCDArray)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!It.IsValid() || !It->TryGetObject(Obj))
			{
				continue;
			}

			// New report element.
			TSharedPtr<FReportElement, ESPMode::ThreadSafe> re = MakeShared<FReportElement, ESPMode::ThreadSafe>();
			TSharedPtr<FJsonValue> JVersion = GetVar(*Obj, Key_Version(), EJson::Number);
			TSharedPtr<FJsonValue> JType = GetVar(*Obj, Key_Type(), EJson::String);
			TSharedPtr<FJsonValue> JMode = GetVar(*Obj, Key_Mode(), EJson::String);
			TSharedPtr<FJsonValue> JKeys = GetVar(*Obj, Key_Keys(), EJson::String);
			TSharedPtr<FJsonValue> JCDNs = GetVar(*Obj, Key_CDNs(), EJson::String);
			TSharedPtr<FJsonValue> JInclude  = GetVar(*Obj, Key_IncludeInRequests(), EJson::String);
			TSharedPtr<FJsonValue> JContentID = GetVar(*Obj, Key_ContentId(), EJson::String);
			TSharedPtr<FJsonValue> JSessionID = GetVar(*Obj, Key_SessionId(), EJson::String);

			FString Type = JType.IsValid() ? JType->AsString() : KV_request();
			// Check supported types.
			if (!Type.Equals(KV_request()) && !Type.Equals(KV_event()))
			{
				UE_LOGF(LogElectraPlayer, Warning, "CMCD element is neither 'request' nor 'event'");
				continue;
			}
			re->Version = JVersion.IsValid() ? (int32)JVersion->AsNumber() : (Type.Equals(KV_event()) ? 2 : 1);
			// Check supported versions.
			if ((Type.Equals(KV_request()) && re->Version > 2) ||
				(Type.Equals(KV_event()) && re->Version != 2))
			{
				UE_LOGF(LogElectraPlayer, Warning, "CMCD element of unsupported version encountered");
				continue;
			}

			re->Type = Type.Equals(KV_request()) ? FReportElement::EType::Request : FReportElement::EType::Event;
			// Mode
			if (re->Type == FReportElement::EType::Request)
			{
				FString Mode = JMode.IsValid() ? JMode->AsString() : KV_headers();
				if (!Mode.Equals(KV_headers()) && !Mode.Equals(KV_query()))
				{
					UE_LOGF(LogElectraPlayer, Warning, "CMCD request element mode is neither 'headers' nor 'query'");
					continue;
				}
				re->Mode = Mode.Equals(KV_headers()) ? FReportElement::EMode::Headers : FReportElement::EMode::Query;
			}
			else
			{
				re->Mode = FReportElement::Body;

				TSharedPtr<FJsonValue> JEvents = GetVar(*Obj, Key_Events(), EJson::String);
				// Events have to be present
				if (!JEvents.IsValid())
				{
					continue;
				}
				TSharedPtr<FJsonValue> JTarget = GetVar(*Obj, Key_Target(), EJson::String);
				TSharedPtr<FJsonValue> JBatchsize = GetVar(*Obj, Key_Batchsize(), EJson::Number);
				TSharedPtr<FJsonValue> JInterval = GetVar(*Obj, Key_Interval(), EJson::Number);
				TSharedPtr<FJsonValue> JAuthorization = GetVar(*Obj, Key_Authorization(), EJson::String);
				TSharedPtr<FJsonValue> JUrlfilter = GetVar(*Obj, Key_Urlfilter(), EJson::String);

				TArray<FString> EnabledEvents;
				JEvents->AsString().ParseIntoArrayWS(EnabledEvents, TEXT(","), true);
				if (EnabledEvents.IsEmpty())
				{
					UE_LOGF(LogElectraPlayer, Warning, "CMCD element gives no events to listen for");
					continue;
				}
				for(auto& Ev : EnabledEvents)
				{
					if (AllEvents.Contains(Ev))
					{
						re->EnableEvent(AllEvents[Ev]);
					}
				}
				// Event target URL must exist and appear valid.
				FURL_RFC3986 th;
				re->Vars.EventData->TargetHost = JTarget.IsValid() ? JTarget->AsString() : FString();
				if (re->Vars.EventData->TargetHost.IsEmpty() || !th.Parse(re->Vars.EventData->TargetHost))
				{
					UE_LOGF(LogElectraPlayer, Warning, "CMCD element target URL missing or invalid");
					continue;
				}
				// Url filter mode.
				FString uf(JUrlfilter.IsValid() ? JUrlfilter->AsString() : FString(TEXT("full")));
				if (uf.Equals(TEXT("full")))		re->Vars.EventData->UrlMode = FReportElement::FVars::FEventData::EUrlMode::Full;
				else if (uf.Equals(TEXT("fullNQ")))	re->Vars.EventData->UrlMode = FReportElement::FVars::FEventData::EUrlMode::FullNQ;
				else if (uf.Equals(TEXT("path")))	re->Vars.EventData->UrlMode = FReportElement::FVars::FEventData::EUrlMode::Path;
				else if (uf.Equals(TEXT("pathNQ")))	re->Vars.EventData->UrlMode = FReportElement::FVars::FEventData::EUrlMode::PathNQ;
				else if (uf.Equals(TEXT("base")))	re->Vars.EventData->UrlMode = FReportElement::FVars::FEventData::EUrlMode::Base;
				else if (uf.Equals(TEXT("baseQ")))	re->Vars.EventData->UrlMode = FReportElement::FVars::FEventData::EUrlMode::BaseQ;
				else
				{
					UE_LOGF(LogElectraPlayer, Warning, "CMCD element has invalid 'urlfilter'");
					continue;
				}
				// Auth header?
				if (JAuthorization.IsValid())
				{
					Electra::HTTP::FHTTPHeader authHdr;
					authHdr.SetFromString(JAuthorization->AsString());
					if (!authHdr.Header.IsEmpty() && !authHdr.Value.IsEmpty())
					{
						re->Vars.EventData->TargetAuthHeader = authHdr.Header;
						re->Vars.EventData->TargetAuthValue = authHdr.Value;
					}
				}
				if (JBatchsize.IsValid())
				{
					re->Vars.EventData->BatchSize = FMath::Clamp((int32) JBatchsize->AsNumber(), 1, 100);
				}
				if (JInterval.IsValid())
				{
					re->Vars.EventData->ReportInterval = FMath::Clamp((int32)(JInterval->AsNumber() * 10.0) / 10.0, 0.0, 600.0);
				}
			}

			// Content and session ID to use with this entry. Use global ones if not specified for this entry.
			re->ContentID = JContentID.IsValid() ? JContentID->AsString() : ContentID;
			re->SessionID = JSessionID.IsValid() ? JSessionID->AsString() : SessionID;

			// Handle enabled keywords.
			FString Keys(JKeys.IsValid() ? JKeys->AsString() : TEXT(""));
			if (Keys.IsEmpty() && re->Type == FReportElement::EType::Request)
			{
				Keys = TEXT("*");
			}
			TArray<FString> EnabledKeywords;
			Keys.ParseIntoArrayWS(EnabledKeywords, TEXT(","), true);
			for(auto& En : EnabledKeywords)
			{
				if (En.Equals(TEXT("*")))
				{
					for(auto& Ak : AllV1Keys)
					{
						re->EnableKey(Ak.Value);
					}
					if (re->Version == 2)
					{
						for(auto& Ak : AllV2Keys)
						{
							re->EnableKey(Ak.Value);
						}
						// In v2 not all keys are enabled in a default configuration. They need to be enabled explicitly.
						re->DisableKey(EKeys::k_tpb);
					}
				}
				else if (AllV1Keys.Contains(En))
				{
					re->EnableKey(AllV1Keys[En]);
				}
				else if (re->Version == 2 && AllV2Keys.Contains(En))
				{
					re->EnableKey(AllV2Keys[En]);
				}
			}
			// With v2 some keys were deprecated
			if (re->Version == 2)
			{
				re->DisableKey(EKeys::k_nrr);
			}

			// CDN filter an and request include types only have a meaning in request mode.
			if (re->Type == FReportElement::EType::Request)
			{
				// CDNs.
				//  - If absent or empty, all CDNs match.
				//  - A "." matches the default CDN
				//       - which is either indicated by a "." (the HLS default pathway)
				//       - or an empty string (no @serviceLocation in (non-DVB !!) DASH)
				// ! Note that if CDNs other than "." are listed then the playlist MUST use pathways (HLS) or @serviceLocation (DASH)!
				// ! Note that in DVB DASH and absent @serviceLocation in the MPD automatically makes it the same as the URL!
				if (JCDNs.IsValid() && !JCDNs->AsString().IsEmpty())
				{
					JCDNs->AsString().ParseIntoArrayWS(re->CDNs, TEXT(","));
				}

				// Included in requests filter.
				if (JInclude.IsValid())
				{
					TArray<FString> incReqs;
					JInclude->AsString().ParseIntoArrayWS(incReqs, TEXT(","));
					for(auto& ir : incReqs)
					{
						if (ir.Equals(IncludeInRequests_Segment()))
						{
							re->EnableRequestType(ERequestType::InitSegment);
							re->EnableRequestType(ERequestType::IndexSegment);
							re->EnableRequestType(ERequestType::Segment);
						}
						else if (ir.Equals(IncludeInRequests_FirstPlaylist()))
						{
							re->EnableRequestType(ERequestType::FirstPlaylist);
						}
						else if (ir.Equals(IncludeInRequests_Playlist()))
						{
							re->EnableRequestType(ERequestType::FirstPlaylist);
							re->EnableRequestType(ERequestType::Playlist);
							re->EnableRequestType(ERequestType::PlaylistUpdate);
						}
						else if (ir.Equals(IncludeInRequests_Steering()))
						{
							re->EnableRequestType(ERequestType::Steering);
						}
						else if (ir.Equals(IncludeInRequests_Other()))
						{
							re->EnableRequestType(ERequestType::Other);
						}
						else if (ir.Equals(IncludeInRequests_DRM()))
						{
							re->EnableRequestType(ERequestType::DRM);
						}
					}
				}
				else
				{
					// Enable all request types by default.
					re->EnableRequestType(ERequestType::InitSegment);
					re->EnableRequestType(ERequestType::IndexSegment);
					re->EnableRequestType(ERequestType::Segment);
					re->EnableRequestType(ERequestType::FirstPlaylist);
					re->EnableRequestType(ERequestType::Playlist);
					re->EnableRequestType(ERequestType::PlaylistUpdate);
					re->EnableRequestType(ERequestType::Steering);
					re->EnableRequestType(ERequestType::Other);
					re->EnableRequestType(ERequestType::DRM);
				}
			}

			// Handle configuration items that are only permitted in the global configuration.
			if (InInitFrom == EInitFrom::GlobalConfig)
			{
				TSharedPtr<FJsonValue> JHosts = GetVar(*Obj, TEXT("hosts"), EJson::String);
				TSharedPtr<FJsonValue> JDisable = GetVar(*Obj, TEXT("disable"), EJson::String);
				// Disabled keywords.
				if (JDisable.IsValid())
				{
					TArray<FString> DisabledKeywords;
					JDisable->AsString().ParseIntoArrayWS(DisabledKeywords, TEXT(","), true);
					for(auto& Dis : DisabledKeywords)
					{
						if (AllV1Keys.Contains(Dis))
						{
							re->DisableKey(AllV1Keys[Dis]);
						}
						else if (re->Version == 2 && AllV2Keys.Contains(Dis))
						{
							re->DisableKey(AllV2Keys[Dis]);
						}
					}
				}

				// Hosts. If empty or only the "*" wildcard we set it as empty which is a match-all later on.
				if (re->Type == FReportElement::EType::Request)
				{
					if (JHosts.IsValid() && !JHosts->AsString().Equals(TEXT("*")))
					{
						JHosts->AsString().ParseIntoArrayWS(re->Hosts, TEXT(","));
						for(int32 i=0; i<re->Hosts.Num(); ++i)
						{
							// Check if the host contains one or more wildcards in it.
							if (re->Hosts[i].Contains(TEXT("*")))
							{
								// Replace '.' with the escape backslash since we need to treat it as a literal.
								FString Host(re->Hosts[i]);
								re->Hosts.RemoveAt(i);
								--i;
								Host.ReplaceInline(TEXT("."), TEXT("\\."));
								// Replace the '*' wildcards with ".*" used with a regex.
								Host.ReplaceInline(TEXT("*"), TEXT(".*"));
								re->HostRegexPatterns.Emplace(MakeUnique<FRegexPattern>(Host));
							}
						}
					}
				}
			}

			// With v2 some keys are required and must not be disabled
			if (re->Version == 2)
			{
				re->EnableKey(EKeys::k_v);
				if (re->Mode == FReportElement::Body)
				{
					re->EnableKey(EKeys::k_ts);
					re->EnableKey(EKeys::k_e);

					re->Vars.EventData->LastHandlingTime = Now;
				}
			}

			// Add to the report elements list.
			NewReportElements.Emplace(MoveTemp(re));
		}

		// Where to insert the new elements
		ReportElementsLock.Lock();
		if (InInitFrom == EInitFrom::GlobalConfig)
		{
			ReportElements = MoveTemp(NewReportElements);
		}
		else
		{
			ReportElements.Insert(MoveTemp(NewReportElements), 0);
		}
		ReportElementsLock.Unlock();
	}
	return true;
}


bool FCMCDHandler::UseParametersFromPlaylist()
{
	return bApplyPlaylistParams;
}

FString FCMCDHandler::UsePlaylistParametersFromKey()
{
	return PlaylistParamImportKey;
}

void FCMCDHandler::UpdateParameters(const FString& InUpdatedConfiguration)
{
	InitializeInternal(EInitFrom::Playlist, InUpdatedConfiguration);
}


void FCMCDHandler::SetStreamingFormat(EStreamingFormat InStreamingFormat)
{
	StreamingFormat = InStreamingFormat;
}

void FCMCDHandler::SetStreamType(EStreamType InStreamType)
{
	StreamType = InStreamType;
}

void FCMCDHandler::SetPlayableBitrateRange(Electra::EStreamType InStreamType, int32 InLowestBitrate, int32 InHighestBitrate)
{
	FBandwidths bw;
	bw.Lowest = InLowestBitrate;
	bw.Highest = InHighestBitrate;
	Bandwidths.Add(InStreamType, MoveTemp(bw));
}

void FCMCDHandler::SetBandwidthLimit(Electra::EStreamType InStreamType, int32 InLimitedBitrate, const FString& InReason)
{
	if (InLimitedBitrate > 0)
	{
		BandwidthLimits.Add(InStreamType, FBandwidthLimit(InReason, InLimitedBitrate));
	}
	else
	{
		BandwidthLimits.Remove(InStreamType);
	}
}



FString FCMCDHandler::RemoveParamsFromURL(FString InURL)
{
	// We need to remove a CMCD parameter from the MPD URL.
	FURL_RFC3986 ParsedURL;
	if (ParsedURL.Parse(InURL))
	{
		TArray<FURL_RFC3986::FQueryParam> qps;
		ParsedURL.GetQueryParams(qps, false, false);
		qps.RemoveAll([](FURL_RFC3986::FQueryParam& e) { return e.Name.Equals(TEXT("CMCD")); });
		ParsedURL.SetQueryParams(qps);
		return ParsedURL.Get();
	}
	return InURL;
}


void FCMCDHandler::SetupRequestObject(ERequestType InRequestType, EObjectType InObject /* 'ot' */, FString& InOutRequestURL, TArray<HTTP::FHTTPHeader>& InOutRequestHeaders, const FString& InCDNId, const FRequestObjectInfo& InObjectInfo)
{
	// If CMCD is not enabled or not for a supported stream format, just return.
	if (!IsEnabled())
	{
		return;
	}

	// Remember the active bitrate
	if ((InObject == EObjectType::VideoOnly || InObject == EObjectType::AudioOnly || InObject == EObjectType::CaptionOrSubtitle || InObject == EObjectType::MuxedAudioAndVideo) &&
		InObjectInfo.MediaStreamType.IsSet() && InObjectInfo.EncodedBitrate.IsSet())
	{
		CurrentlyActiveBandwidths.Add(InObjectInfo.MediaStreamType.GetValue(), InObjectInfo.EncodedBitrate.GetValue());
	}

	// Get the host the request is to be made to. If that fails, just leave.
	FURL_RFC3986 RequestHost;
	if (!RequestHost.Parse(InOutRequestURL))
	{
		return;
	}
	FString Host(RequestHost.GetHost());
	for(auto& Req : ReportElements)
	{
		// We handle only 'request' here. Events are, well, event driven.
		if (Req->Type != FReportElement::EType::Request)
		{
			continue;
		}

		// Is the request type a match? If not skip to the next.
		if (!Req->IsRequestTypeEnabled(InRequestType))
		{
			continue;
		}

		// Filter for CDN? No CDNs means any CDN matches.
		if (Req->CDNs.Num())
		{
			bool bCDNMatch = false;
			for(auto& cdn : Req->CDNs)
			{
				// If the CDN filter is "." then this allows for an empty CDN ID or the "."
				// Otherwise the CDN must be a case-insensitive match.
				if ((cdn.Equals(TEXT(".")) && (InCDNId.IsEmpty() || InCDNId.Equals(TEXT(".")))) ||
					(cdn.Equals(InCDNId, ESearchCase::IgnoreCase)))
				{
					bCDNMatch = true;
					break;
				}
			}
			if (!bCDNMatch)
			{
				continue;
			}
		}

		// Match for host?
		bool bMatch = (Req->Hosts.IsEmpty() && Req->HostRegexPatterns.IsEmpty()) || Req->Hosts.Contains(Host);
		if (!bMatch && !Req->HostRegexPatterns.IsEmpty())
		{
			for(int32 i=0; i<Req->HostRegexPatterns.Num(); ++i)
			{
				FRegexMatcher HostNameMatcher(*Req->HostRegexPatterns[i], Host);
				if (HostNameMatcher.FindNext())
				{
					bMatch = true;
					break;
				}
			}
		}
		if (bMatch)
		{
			// Hostname matches, apply this report
			ApplyReport(RequestHost, *Req, InRequestType, InObject, InOutRequestURL, InOutRequestHeaders, InObjectInfo);
			// Leave the loop. The first matching request wins.
			break;
		}
	}
}

void FCMCDHandler::ApplyReport(FURL_RFC3986& InOutRequestHost, const FReportElement& InParams, ERequestType InRequestType, EObjectType InObject, FString& InOutRequestURL, TArray<HTTP::FHTTPHeader>& InOutRequestHeaders, const FRequestObjectInfo& InObjectInfo)
{
	FReqHeaders Headers;
	switch(InObject)
	{
		case EObjectType::ManifestOrPlaylist:
		{
			ApplyManifestOrPlaylist(Headers, InParams, InObjectInfo);
			break;
		}
		case EObjectType::InitSegment:
		{
			ApplyInitSegment(Headers, InParams, InObjectInfo);
			break;
		}
		case EObjectType::VideoOnly:
		case EObjectType::AudioOnly:
		case EObjectType::MuxedAudioAndVideo:
		case EObjectType::CaptionOrSubtitle:
		case EObjectType::TimedTextTrack:
		{
			ApplyMediaSegment(Headers, InObject, InParams, InObjectInfo, InOutRequestHost);
			break;
		}
		case EObjectType::Other:
		{
			ApplyGeneric(Headers, InParams, InObjectInfo);
			break;
		}
	}


	// Add as headers or as query parameters?
	if (InParams.Mode == FReportElement::EMode::Query)
	{
		TArray<FString> AllHeaders(Headers.Request);
		AllHeaders.Append(Headers.Object);
		AllHeaders.Append(Headers.Status);
		AllHeaders.Append(Headers.Session);
		if (AllHeaders.Num())
		{
			AllHeaders.Sort();
			TArray<FURL_RFC3986::FQueryParam> qps;
			if (!FURL_RFC3986::UrlEncode(qps.Emplace_GetRef().Value, MakeList(AllHeaders), FString()))
			{
				return;
			}
			qps[0].Name = TEXT("CMCD");
			InOutRequestHost.AddOrUpdateQueryParams(qps);
			InOutRequestURL = InOutRequestHost.Get();
		}
	}
	else if (InParams.Mode == FReportElement::EMode::Headers)
	{
		HTTP::FHTTPHeader Hdr;
		if (Headers.Request.Num())
		{
			Headers.Request.Sort();
			Hdr.Value = MakeList(Headers.Request);
			Hdr.Header = TEXT("CMCD-Request");
			InOutRequestHeaders.Emplace(MoveTemp(Hdr));
		}
		if (Headers.Object.Num())
		{
			Headers.Object.Sort();
			Hdr.Value = MakeList(Headers.Object);
			Hdr.Header = TEXT("CMCD-Object");
			InOutRequestHeaders.Emplace(MoveTemp(Hdr));
		}
		if (Headers.Status.Num())
		{
			Headers.Status.Sort();
			Hdr.Value = MakeList(Headers.Status);
			Hdr.Header = TEXT("CMCD-Status");
			InOutRequestHeaders.Emplace(MoveTemp(Hdr));
		}
		if (Headers.Session.Num())
		{
			Headers.Session.Sort();
			Hdr.Value = MakeList(Headers.Session);
			Hdr.Header = TEXT("CMCD-Session");
			InOutRequestHeaders.Emplace(MoveTemp(Hdr));
		}
	}
}


void FCMCDHandler::Add_common(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	// cid, pr, sf, sid, st, su, v
	Add_cid(OutHeaders, InParams);
	if (PlayerSessionServices->GetPlayerARBControl())
	{
		Add_pr(OutHeaders, InParams, PlayerSessionServices->GetPlayerARBControl()->ABRGetPlaySpeed().GetAsSeconds());
	}
	Add_sf(OutHeaders, InParams);
	Add_sid(OutHeaders, InParams);
	Add_st(OutHeaders, InParams);
	Add_su(OutHeaders, InParams);
	Add_v(OutHeaders, InParams);
	Add_platform(OutHeaders, InParams);
	Add_limitreason(OutHeaders, InParams);

	// v2: ec, ltc, msd, pb, pt, sn, sta
	Add_ec(OutHeaders, InParams);
	Add_ltc(OutHeaders, InParams);
	Add_msd(OutHeaders, InParams);
	Add_pb(OutHeaders, InParams);
	Add_pt(OutHeaders, InParams);
	Add_sn(OutHeaders, InParams);
	Add_sta(OutHeaders, InParams);

	// Fields that could be sent if we supported them
	// Add_bg()
}

void FCMCDHandler::Add_SegmentCommon(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	Add_bs(OutHeaders, InObject, InParams);
	Add_bsa(OutHeaders, InParams);
	Add_bsd(OutHeaders, InParams);
	Add_bsda(OutHeaders, InParams);
	Add_dfa(OutHeaders, InObject, InParams);
	Add_lb(OutHeaders, InParams, InObjectInfo);
	Add_tb(OutHeaders, InParams, InObjectInfo);
	Add_tbl(OutHeaders, InObject, InParams);
	Add_tpb(OutHeaders, InObject, InParams);
}

void FCMCDHandler::Add_BufferLevel(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams)
{
	// Get the current buffer level.
	if (InObject == EObjectType::VideoOnly || InObject == EObjectType::AudioOnly || InObject == EObjectType::MuxedAudioAndVideo)
	{
		if (PlayerSessionServices->GetPlayerARBControl())
		{
			int32 blV = -1;
			int32 blA = -1;
			if (InObject == EObjectType::VideoOnly || InObject == EObjectType::MuxedAudioAndVideo || InParams.Type == FReportElement::EType::Event)
			{
				IPlayerABRLiveControl::FABRBufferStats BufferStatsV;
				PlayerSessionServices->GetPlayerARBControl()->ABRGetStreamBufferStats(BufferStatsV, Electra::EStreamType::Video);
				blV = (((int32)BufferStatsV.PlayableContentDuration.GetAsMilliseconds() + 50) / 100) * 100;
			}
			if (InObject == EObjectType::AudioOnly || InObject == EObjectType::MuxedAudioAndVideo || InParams.Type == FReportElement::EType::Event)
			{
				IPlayerABRLiveControl::FABRBufferStats BufferStatsA;
				PlayerSessionServices->GetPlayerARBControl()->ABRGetStreamBufferStats(BufferStatsA, Electra::EStreamType::Audio);
				blA = (((int32)BufferStatsA.PlayableContentDuration.GetAsMilliseconds() + 50) / 100) * 100;
			}
			/*
			if (InObject == EObjectType::CaptionOrSubtitle || InObject == EObjectType::TimedTextTrack)
			{
				IPlayerABRLiveControl::FABRBufferStats BufferStatsS;
				PlayerSessionServices->GetPlayerARBControl()->ABRGetStreamBufferStats(BufferStatsS, Electra::EStreamType::Subtitle);
			}
			*/
			Add_bl(OutHeaders, InObject, InParams, blV, blA);
		}
	}
}


void FCMCDHandler::ApplyManifestOrPlaylist(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	Add_ot(OutHeaders, InParams, GetOT(EObjectType::ManifestOrPlaylist));
	Add_common(OutHeaders, InParams);
}

void FCMCDHandler::ApplyGeneric(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	Add_ot(OutHeaders, InParams, GetOT(EObjectType::Other));
	Add_common(OutHeaders, InParams);
}

void FCMCDHandler::ApplyInitSegment(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	const EObjectType ot = EObjectType::InitSegment;
	Add_ot(OutHeaders, InParams, GetOT(ot));
	Add_common(OutHeaders, InParams);
	Add_BufferLevel(OutHeaders, ot, InParams);
	Add_br(OutHeaders, InParams, InObjectInfo);
	Add_SegmentCommon(OutHeaders, ot, InParams, InObjectInfo);
}

void FCMCDHandler::ApplyMediaSegment(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo, const FURL_RFC3986& InRequestHost)
{
	Add_ot(OutHeaders, InParams, GetOT(InObject));
	Add_common(OutHeaders, InParams);
	Add_BufferLevel(OutHeaders, InObject, InParams);
	Add_d(OutHeaders, InParams, InObjectInfo);
	// Do not add `dl` for now. We do not want a CDN to use this to throttle delivery.
	if (PlayerSessionServices->GetStreamSelector())
	{
		int32 mtp = (int32)(((PlayerSessionServices->GetStreamSelector()->GetAverageBandwidth() + 50000) / 100000) * 100);
		Add_mtp(OutHeaders, InParams, mtp);
	}
	Add_nornrr(OutHeaders, InRequestHost, InParams, InObjectInfo);
	// Do not add `rtp` for now. We do not want a CDN to use this to throttle delivery.
	Add_br(OutHeaders, InParams, InObjectInfo);
	Add_SegmentCommon(OutHeaders, InObject, InParams, InObjectInfo);
}

const TCHAR* FCMCDHandler::GetOT(EObjectType InObject)
{
	switch(InObject)
	{
		case EObjectType::ManifestOrPlaylist:		return TEXT("m");
		case EObjectType::AudioOnly:				return TEXT("a");
		case EObjectType::VideoOnly:				return TEXT("v");
		case EObjectType::MuxedAudioAndVideo:		return TEXT("av");
		case EObjectType::InitSegment:				return TEXT("i");
		case EObjectType::CaptionOrSubtitle:		return TEXT("c");
		case EObjectType::TimedTextTrack:			return TEXT("tt");
		case EObjectType::CryptoKeyLicenseOrCert:	return TEXT("k");
		case EObjectType::Other:					return TEXT("o");
		default:									return TEXT("");
	}
}

const TCHAR* FCMCDHandler::GetStreamTypeToken(const FRequestObjectInfo& InObjectInfo)
{
	switch(InObjectInfo.MediaStreamType.Get(Electra::EStreamType::Unsupported))
	{
		case Electra::EStreamType::Video:	return TEXT("v");
		case Electra::EStreamType::Audio:	return TEXT("a");
		case Electra::EStreamType::Subtitle:return TEXT("c");
		default:							return TEXT("o");
	}
}


void FCMCDHandler::Add_br(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	if (InParams.IsKeyEnabled(EKeys::k_br) && InObjectInfo.EncodedBitrate.Get(0) > 0)
	{
		if (InParams.Version == 1)
		{
			OutHeaders.Object.Emplace(FString::Printf(TEXT("br=%d"), InObjectInfo.EncodedBitrate.GetValue() / 1000));
		}
		else
		{
			OutHeaders.Object.Emplace(FString::Printf(TEXT("br=(%d;%s)"), InObjectInfo.EncodedBitrate.GetValue() / 1000, GetStreamTypeToken(InObjectInfo)));
		}
	}
}

void FCMCDHandler::Add_bl(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams, int32 InBufferLengthV, int32 InBufferLengthA)
{
	if (InParams.IsKeyEnabled(EKeys::k_bl))
	{
		if (InParams.Version == 1)
		{
			int32 bl = InObject == EObjectType::VideoOnly ? InBufferLengthV :
					   InObject == EObjectType::AudioOnly ? InBufferLengthA :
					   InObject == EObjectType::MuxedAudioAndVideo ? InBufferLengthV + InBufferLengthA : -1;
			if (bl >= 0)
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("bl=%d"), bl));
			}
		}
		else
		{
			if (InBufferLengthV >= 0 && InBufferLengthA >= 0)
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("bl=(%d;v %d;a)"), InBufferLengthV, InBufferLengthA));
			}
			else if (InBufferLengthV >= 0)
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("bl=(%d;v)"), InBufferLengthV));
			}
			else
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("bl=(%d;a)"), InBufferLengthA));
			}
		}
	}
}

void FCMCDHandler::Add_bs(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams)
{
	bool bWasStarved = Vars.LastVideoRebufferCount != Vars.NumRebufferingsVideo || Vars.LastAudioRebufferCount != Vars.NumRebufferingsAudio;
	Vars.LastVideoRebufferCount = Vars.NumRebufferingsVideo;
	Vars.LastAudioRebufferCount = Vars.NumRebufferingsAudio;
	if (bWasStarved && InParams.IsKeyEnabled(EKeys::k_bs))
	{
		OutHeaders.Status.Emplace(TEXT("bs"));
	}
}

void FCMCDHandler::Add_cid(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.IsKeyEnabled(EKeys::k_cid) && InParams.ContentID.Len())
	{
		OutHeaders.Session.Emplace(FString::Printf(TEXT("cid=\"%s\""), *InParams.ContentID));
	}
}

void FCMCDHandler::Add_d(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	if (InObjectInfo.ObjectDuration.IsSet() && InParams.IsKeyEnabled(EKeys::k_d))
	{
		OutHeaders.Object.Emplace(FString::Printf(TEXT("d=%d"), InObjectInfo.ObjectDuration.GetValue()));
	}
}

void FCMCDHandler::Add_mtp(FReqHeaders& OutHeaders, const FReportElement& InParams, int32 InMeasuredThroughput)
{
	if (InMeasuredThroughput > 0 && InParams.IsKeyEnabled(EKeys::k_mtp))
	{
		if (InParams.Version == 1)
		{
			OutHeaders.Request.Emplace(FString::Printf(TEXT("mtp=%d"), InMeasuredThroughput));
		}
		else
		{
			if (Vars.CurrentRenderBitrateVideo > 0)
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("mtp=(%d;v)"), InMeasuredThroughput));
			}
			else if (Vars.CurrentRenderBitrateAudio > 0)
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("mtp=(%d;a)"), InMeasuredThroughput));
			}
		}
	}
}

void FCMCDHandler::Add_nornrr(FReqHeaders& OutHeaders, const FURL_RFC3986& InRequestHost, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	if (InObjectInfo.NextObjectRequest.Num())
	{
		if (InParams.Version == 1)
		{
			// Next segment is a range within the current segment?
			if (InObjectInfo.NextObjectRequest[0].URL.IsEmpty() && !InObjectInfo.NextObjectRequest[0].Range.IsEmpty() && InParams.IsKeyEnabled(EKeys::k_nrr))
			{
				OutHeaders.Request.Emplace(FString::Printf(TEXT("nrr=%s"), *InObjectInfo.NextObjectRequest[0].Range));
			}
			// Next segment is a full segment?
			else if (!InObjectInfo.NextObjectRequest[0].URL.IsEmpty() && InObjectInfo.NextObjectRequest[0].Range.IsEmpty() && InParams.IsKeyEnabled(EKeys::k_nor))
			{
				FString Rel, EscRel;
				if (!InRequestHost.MakeRelativePath(Rel, InObjectInfo.NextObjectRequest[0].URL) ||
					!FURL_RFC3986::UrlEncode(EscRel, Rel, FString()))
				{
					return;
				}
				if (EscRel.Len())
				{
					OutHeaders.Request.Emplace(FString::Printf(TEXT("nor=\"%s\""), *EscRel));
				}
			}
			// Next segment is a part of a segment?
			else if (!InObjectInfo.NextObjectRequest[0].URL.IsEmpty() && !InObjectInfo.NextObjectRequest[0].Range.IsEmpty() && InParams.IsKeyEnabled(EKeys::k_nor) && InParams.IsKeyEnabled(EKeys::k_nrr))
			{
				FString Rel, EscRel;
				if (!InRequestHost.MakeRelativePath(Rel, InObjectInfo.NextObjectRequest[0].URL) ||
					!FURL_RFC3986::UrlEncode(EscRel, Rel, FString()))
				{
					return;
				}
				if (EscRel.Len())
				{
					OutHeaders.Request.Emplace(FString::Printf(TEXT("nor=\"%s\""), *EscRel));
				}
				OutHeaders.Request.Emplace(FString::Printf(TEXT("nrr=%s"), *InObjectInfo.NextObjectRequest[0].Range));
			}
		}
		else if (InParams.IsKeyEnabled(EKeys::k_nor))
		{
			FString nor(TEXT("nor=("));
			// v2 has dropped 'nrr'. Ranges are now a parameter of the url given for 'nor'.
			for(int32 i=0; i<InObjectInfo.NextObjectRequest.Num(); ++i)
			{
				FString norUrl;
				if (InObjectInfo.NextObjectRequest[i].URL.IsEmpty())
				{
					norUrl = InRequestHost.GetLastPathComponent();
					if (!InRequestHost.GetQuery().IsEmpty())
					{
						norUrl.AppendChar(TCHAR('?'));
						norUrl.Append(InRequestHost.GetQuery());
					}
				}
				else if (!InRequestHost.MakeRelativePath(norUrl, InObjectInfo.NextObjectRequest[i].URL))
				{
					return;
				}
				if (norUrl.IsEmpty())
				{
					return;
				}
				FString NorEsc;
				if (!FURL_RFC3986::UrlEncode(NorEsc, norUrl, FString()))
				{
					return;
				}
				if (i)
				{
					nor.AppendChar(TCHAR(' '));
				}
				nor.AppendChar(TCHAR('"'));
				nor.Append(NorEsc);
				nor.AppendChar(TCHAR('"'));
				if (!InObjectInfo.NextObjectRequest[i].Range.IsEmpty())
				{
					nor.Append(FString::Printf(TEXT(";r=\"%s\""), *InObjectInfo.NextObjectRequest[i].Range));
				}
			}
			nor.AppendChar(TCHAR(')'));
			OutHeaders.Request.Emplace(MoveTemp(nor));
		}
	}
}

void FCMCDHandler::Add_ot(FReqHeaders& OutHeaders, const FReportElement& InParams, const TCHAR* InOT)
{
	if (InParams.IsKeyEnabled(EKeys::k_ot))
	{
		OutHeaders.Object.Emplace(FString::Printf(TEXT("ot=%s"), InOT));
	}
}

void FCMCDHandler::Add_pr(FReqHeaders& OutHeaders, const FReportElement& InParams, double InPlayRate)
{
	if (InPlayRate != 1.0 && InParams.IsKeyEnabled(EKeys::k_pr))
	{
		if (InParams.Version == 1)
		{
			OutHeaders.Session.Emplace(FString::Printf(TEXT("pr=%s"), *FString::SanitizeFloat(InPlayRate, 0)));
		}
		else
		{
			// In v2 this goes into "status", while in v1 it went into "session".
			// Note: v2 specs do not call this out like it does for other values, so maybe this is a mistake and not intended?
			OutHeaders.Status.Emplace(FString::Printf(TEXT("pr=%s"), *FString::SanitizeFloat(InPlayRate, 0)));
		}
	}
}

void FCMCDHandler::Add_sf(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.IsKeyEnabled(EKeys::k_sf))
	{
		switch(StreamingFormat)
		{
			case EStreamingFormat::HLS:
			{
				OutHeaders.Session.Emplace(TEXT("sf=h"));
				break;
			}
			case EStreamingFormat::DASH:
			{
				OutHeaders.Session.Emplace(TEXT("sf=d"));
				break;
			}
			default:
			{
				unimplemented();
				break;
			}
		}
	}
}

void FCMCDHandler::Add_sid(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.IsKeyEnabled(EKeys::k_sid) && InParams.SessionID.Len())
	{
		OutHeaders.Session.Emplace(FString::Printf(TEXT("sid=\"%s\""), *InParams.SessionID));
	}
}

void FCMCDHandler::Add_st(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.IsKeyEnabled(EKeys::k_st))
	{
		if (StreamType == EStreamType::VOD)
		{
			OutHeaders.Session.Emplace(TEXT("st=v"));
		}
		else if (StreamType == EStreamType::Live)
		{
			OutHeaders.Session.Emplace(TEXT("st=l"));
		}
		else if (StreamType == EStreamType::LowLatencyLive)
		{
			if (InParams.Version == 1)
			{
				OutHeaders.Session.Emplace(TEXT("st=l"));
			}
			else
			{
				OutHeaders.Session.Emplace(TEXT("st=ll"));
			}
		}
	}
}

void FCMCDHandler::Add_su(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (Vars.bIsStartup && InParams.IsKeyEnabled(EKeys::k_su))
	{
		OutHeaders.Request.Emplace(TEXT("su"));
	}
}

void FCMCDHandler::Add_tb(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	if (InParams.IsKeyEnabled(EKeys::k_tb))
	{
		if (InParams.Type == FReportElement::EType::Event)
		{
			if (Bandwidths.Contains(Electra::EStreamType::Video) && Bandwidths.Contains(Electra::EStreamType::Audio))
			{
				OutHeaders.Object.Emplace(FString::Printf(TEXT("tb=(%d;v %d;a)"), Bandwidths[Electra::EStreamType::Video].Highest / 1000, Bandwidths[Electra::EStreamType::Audio].Highest / 1000));
			}
			else if (Bandwidths.Contains(Electra::EStreamType::Video))
			{
				OutHeaders.Object.Emplace(FString::Printf(TEXT("tb=(%d;v)"), Bandwidths[Electra::EStreamType::Video].Highest / 1000));
			}
			else if (Bandwidths.Contains(Electra::EStreamType::Audio))
			{
				OutHeaders.Object.Emplace(FString::Printf(TEXT("tb=(%d;a)"), Bandwidths[Electra::EStreamType::Audio].Highest / 1000));
			}
		}
		else if (InObjectInfo.MediaStreamType.IsSet() && Bandwidths.Contains(InObjectInfo.MediaStreamType.GetValue()))
		{
			if (int32 bw = Bandwidths[InObjectInfo.MediaStreamType.GetValue()].Highest)
			{
				if (InParams.Version == 1)
				{
					OutHeaders.Object.Emplace(FString::Printf(TEXT("tb=%d"), bw / 1000));
				}
				else
				{
					if (InObjectInfo.MediaStreamType.GetValue() == Electra::EStreamType::Video)
					{
						OutHeaders.Object.Emplace(FString::Printf(TEXT("tb=(%d;v)"), bw / 1000));
					}
					else if (InObjectInfo.MediaStreamType.GetValue() == Electra::EStreamType::Audio)
					{
						OutHeaders.Object.Emplace(FString::Printf(TEXT("tb=(%d;a)"), bw / 1000));
					}
				}
			}
		}
	}
}

void FCMCDHandler::Add_v(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version > 1 && InParams.IsKeyEnabled(EKeys::k_v))
	{
		OutHeaders.Session.Emplace(FString::Printf(TEXT("v=%d"), InParams.Version));
	}
}

void FCMCDHandler::Add_platform(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (PlatformKey.Len() && PlatformID.Len())
	{
		OutHeaders.Session.Emplace(FString::Printf(TEXT("%s=\"%s\""), *PlatformKey, *PlatformID));
	}
}

void FCMCDHandler::Add_limitreason(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (LimitReasonKey.Len())
	{
		FString Reason;
		if (BandwidthLimits.Contains(Electra::EStreamType::Video))
		{
			Reason = BandwidthLimits[Electra::EStreamType::Video].Reason;
		}
		else if (BandwidthLimits.Contains(Electra::EStreamType::Audio))
		{
			Reason = BandwidthLimits[Electra::EStreamType::Audio].Reason;
		}
		if (Reason.Len())
		{
			OutHeaders.Object.Emplace(FString::Printf(TEXT("%s=\"%s\""), *LimitReasonKey, *Reason));
		}
	}
}

void FCMCDHandler::Add_ec(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_ec))
	{
		InParams.Vars.RecentErrors.Empty();
		return;
	}
	InParams.Vars.Lock();
	if (InParams.Vars.RecentErrors.Num())
	{
		FString Msg = TEXT("ec=(");
		for(int32 i=0; i<InParams.Vars.RecentErrors.Num(); ++i)
		{
			if (i)
			{
				Msg.Append(TEXT(" "));
			}
			Msg.Append(InParams.Vars.RecentErrors[i]);
		}
		Msg.Append(TEXT(")"));
		InParams.Vars.RecentErrors.Empty();
		OutHeaders.Status.Emplace(MoveTemp(Msg));
	}
	InParams.Vars.Unlock();
}

void FCMCDHandler::Add_ltc(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_ltc))
	{
		return;
	}
	if (StreamType != EStreamType::Live && StreamType != EStreamType::LowLatencyLive)
	{
		return;
	}
	int64 LatencyMillis = PlayerSessionServices->GetPlayerARBControl() ? PlayerSessionServices->GetPlayerARBControl()->ABRGetLatency().GetAsMilliseconds(-1) : 0;
	if (LatencyMillis > 0)
	{
		OutHeaders.Request.Emplace(FString::Printf(TEXT("ltc=%lld"), (long long int)LatencyMillis));
	}
}

void FCMCDHandler::Add_msd(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	InParams.Vars.Lock();
	if (InParams.Version < 2 || InParams.Vars.MediaStartDelay < 0.0 || !InParams.IsKeyEnabled(EKeys::k_msd))
	{
		InParams.Vars.Unlock();
		return;
	}
	int64 millis = (int64)(InParams.Vars.MediaStartDelay * 1000.0);
	InParams.Vars.MediaStartDelay = -1.0;
	InParams.Vars.Unlock();
	OutHeaders.Session.Emplace(FString::Printf(TEXT("msd=%lld"), (long long int)millis));
}

void FCMCDHandler::Add_pb(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_pb))
	{
		return;
	}
	int32 brV = Vars.CurrentRenderBitrateVideo / 1000;
	int32 brA = Vars.CurrentRenderBitrateAudio / 1000;
	if (brV > 0 && brA > 0)
	{
		OutHeaders.Request.Emplace(FString::Printf(TEXT("pb=(%d;v %d;a)"), brV, brA));
	}
	else if (brV > 0)
	{
		OutHeaders.Request.Emplace(FString::Printf(TEXT("pb=(%d;v)"), brV));
	}
	else if (brA > 0)
	{
		OutHeaders.Request.Emplace(FString::Printf(TEXT("pb=(%d;a)"), brA));
	}
}

void FCMCDHandler::Add_pt(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_pt))
	{
		return;
	}
	int64 PlayPosMillis = PlayerSessionServices->GetPlayerARBControl() ? PlayerSessionServices->GetPlayerARBControl()->ABRGetPlayPosition().GetAsMilliseconds(-1) : -1;
	if (PlayPosMillis >= 0)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("pt=%lld"), (long long int)PlayPosMillis));
	}
}

void FCMCDHandler::Add_sn(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	uint32 sn = ++InParams.Vars.NextN - 1;
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_sn))
	{
		return;
	}
	OutHeaders.Request.Emplace(FString::Printf(TEXT("sn=%u"), sn));
}

void FCMCDHandler::Add_sta(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_sta))
	{
		return;
	}
	TCHAR s;
	switch(Vars.State)
	{
		default:									return;
		case EState::Starting:		s = TCHAR('s');	break;
		case EState::Playing:		s = TCHAR('p');	break;
		case EState::Seeking:		s = TCHAR('k');	break;
		case EState::Rebuffering:	s = TCHAR('r');	break;
		case EState::Paused:		s = TCHAR('a');	break;
		case EState::Ended:			s = TCHAR('e');	break;
		case EState::FatalError:	s = TCHAR('f');	break;
		case EState::Quit:			s = TCHAR('q');	break;
		case EState::Preloading:	s = TCHAR('d');	break;
	}
	OutHeaders.Request.Emplace(FString::Printf(TEXT("sta=%c"), s));
}


void FCMCDHandler::Add_bsa(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_bsa))
	{
		return;
	}
	if (Vars.NumRebufferingsVideo && Vars.NumRebufferingsAudio)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("bsa=(%u;v %u;a)"), Vars.NumRebufferingsVideo, Vars.NumRebufferingsAudio));
	}
	else if (Vars.NumRebufferingsVideo)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("bsa=(%u;v)"), Vars.NumRebufferingsVideo));
	}
	else if (Vars.NumRebufferingsAudio)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("bsa=(%u;a)"), Vars.NumRebufferingsAudio));
	}
}

void FCMCDHandler::Add_bsd(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_bsd))
	{
		return;
	}

	int32 nb = Vars.RebufferingDurationsVideoMillis.Num() + Vars.RebufferingDurationsAudioMillis.Num();
	if (nb)
	{
		FString bsd(TEXT("bsd=("));
		int32 j=0;
		for(int32 i=0; i<Vars.RebufferingDurationsVideoMillis.Num(); ++i, ++j)
		{
			if (j)
			{
				bsd.Append(TEXT(" "));
			}
			bsd.Append(FString::Printf(TEXT("%u;v"), Vars.RebufferingDurationsVideoMillis[i]));
		}
		for(int32 i=0; i<Vars.RebufferingDurationsAudioMillis.Num(); ++i, ++j)
		{
			if (j)
			{
				bsd.Append(TEXT(" "));
			}
			bsd.Append(FString::Printf(TEXT("%u;a"), Vars.RebufferingDurationsAudioMillis[i]));
		}
		bsd.Append(TEXT(")"));
		OutHeaders.Status.Emplace(MoveTemp(bsd));
		Vars.RebufferingDurationsVideoMillis.Empty();
		Vars.RebufferingDurationsAudioMillis.Empty();
	}
}

void FCMCDHandler::Add_bsda(FReqHeaders& OutHeaders, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_bsda))
	{
		return;
	}
	if (Vars.TotalRebufferingDurationVideo && Vars.TotalRebufferingDurationAudio)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("bsda=(%d;v %d;a)"), (int32)(Vars.TotalRebufferingDurationVideo * 1000.0), (int32)(Vars.TotalRebufferingDurationAudio * 1000.0)));
	}
	else if (Vars.TotalRebufferingDurationVideo)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("bsda=(%d;v)"), (int32)(Vars.TotalRebufferingDurationVideo * 1000.0)));
	}
	else if (Vars.TotalRebufferingDurationAudio)
	{
		OutHeaders.Status.Emplace(FString::Printf(TEXT("bsda=(%d;a)"), (int32)(Vars.TotalRebufferingDurationAudio * 1000.0)));
	}
}

void FCMCDHandler::Add_dfa(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_dfa))
	{
		return;
	}
	if (InObject == EObjectType::VideoOnly || InObject == EObjectType::MuxedAudioAndVideo || InObject == EObjectType::Other)
	{
		if (Vars.NumDroppedVideoFrames)
		{
			// CTA-5004-B states that the value is just an integer and not an inner list, which means that this will only
			// include dropped video frames, not audio frames.
			// OutHeaders.Request.Emplace(FString::Printf(TEXT("dfa=(%llu;v)"), (long long unsigned) Vars.NumDroppedVideoFrames));
			OutHeaders.Request.Emplace(FString::Printf(TEXT("dfa=%llu"), (long long unsigned) Vars.NumDroppedVideoFrames));
		}
	}
}

void FCMCDHandler::Add_lb(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo)
{
	if (InParams.Version > 1 && InParams.IsKeyEnabled(EKeys::k_lb))
	{
		if (InParams.Type == FReportElement::EType::Event)
		{
			if (Bandwidths.Contains(Electra::EStreamType::Video) && Bandwidths.Contains(Electra::EStreamType::Audio))
			{
				OutHeaders.Object.Emplace(FString::Printf(TEXT("lb=(%d;v %d;a)"), Bandwidths[Electra::EStreamType::Video].Lowest / 1000, Bandwidths[Electra::EStreamType::Audio].Lowest / 1000));
			}
			else if (Bandwidths.Contains(Electra::EStreamType::Video))
			{
				OutHeaders.Object.Emplace(FString::Printf(TEXT("lb=(%d;v)"), Bandwidths[Electra::EStreamType::Video].Lowest / 1000));
			}
			else if (Bandwidths.Contains(Electra::EStreamType::Audio))
			{
				OutHeaders.Object.Emplace(FString::Printf(TEXT("lb=(%d;a)"), Bandwidths[Electra::EStreamType::Audio].Lowest / 1000));
			}
		}
		else if (InObjectInfo.MediaStreamType.IsSet() && Bandwidths.Contains(InObjectInfo.MediaStreamType.GetValue()))
		{
			if (int32 bw = Bandwidths[InObjectInfo.MediaStreamType.GetValue()].Lowest)
			{
				if (InObjectInfo.MediaStreamType.GetValue() == Electra::EStreamType::Video)
				{
					OutHeaders.Object.Emplace(FString::Printf(TEXT("lb=(%d;v)"), bw / 1000));
				}
				else if (InObjectInfo.MediaStreamType.GetValue() == Electra::EStreamType::Audio)
				{
					OutHeaders.Object.Emplace(FString::Printf(TEXT("lb=(%d;a)"), bw / 1000));
				}
			}
		}
	}
}

void FCMCDHandler::Add_tbl(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_tbl))
	{
		return;
	}
	if (InParams.Type == FReportElement::EType::Event)
	{
		if (MaxBufferDurationVideo.IsValid() && MaxBufferDurationAudio.IsValid())
		{
			OutHeaders.Request.Emplace(FString::Printf(TEXT("tbl=(%u;v %u;a)"), (uint32)MaxBufferDurationVideo.GetAsMilliseconds(), (uint32)MaxBufferDurationAudio.GetAsMilliseconds()));
		}
		else if (MaxBufferDurationVideo.IsValid())
		{
			OutHeaders.Request.Emplace(FString::Printf(TEXT("tbl=(%u;v)"), (uint32)MaxBufferDurationVideo.GetAsMilliseconds()));
		}
		else if (MaxBufferDurationAudio.IsValid())
		{
			OutHeaders.Request.Emplace(FString::Printf(TEXT("tbl=(%u;a)"), (uint32)MaxBufferDurationAudio.GetAsMilliseconds()));
		}
	}
	else if ((InObject == EObjectType::VideoOnly || InObject == EObjectType::MuxedAudioAndVideo) && MaxBufferDurationVideo.IsValid())
	{
		OutHeaders.Request.Emplace(FString::Printf(TEXT("tbl=(%u;v)"), (uint32)MaxBufferDurationVideo.GetAsMilliseconds()));
	}
	else if (InObject == EObjectType::AudioOnly && MaxBufferDurationAudio.IsValid())
	{
		OutHeaders.Request.Emplace(FString::Printf(TEXT("tbl=(%u;a)"), (uint32)MaxBufferDurationAudio.GetAsMilliseconds()));
	}
}

void FCMCDHandler::Add_tpb(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams)
{
	if (InParams.Version < 2 || !InParams.IsKeyEnabled(EKeys::k_tpb))
	{
		return;
	}
	if (InParams.Type == FReportElement::EType::Event)
	{
		if (BandwidthLimits.Contains(Electra::EStreamType::Video) && BandwidthLimits.Contains(Electra::EStreamType::Audio))
		{
			OutHeaders.Object.Emplace(FString::Printf(TEXT("tpb=(%d;v %d;a)"), BandwidthLimits[Electra::EStreamType::Video].Limit / 1000, BandwidthLimits[Electra::EStreamType::Audio].Limit / 1000));
		}
		else if (BandwidthLimits.Contains(Electra::EStreamType::Video))
		{
			OutHeaders.Object.Emplace(FString::Printf(TEXT("tpb=(%d;v)"), BandwidthLimits[Electra::EStreamType::Video].Limit / 1000));
		}
		else if (BandwidthLimits.Contains(Electra::EStreamType::Audio))
		{
			OutHeaders.Object.Emplace(FString::Printf(TEXT("tpb=(%d;a)"), BandwidthLimits[Electra::EStreamType::Audio].Limit / 1000));
		}
	}
	else if ((InObject == EObjectType::VideoOnly || InObject == EObjectType::MuxedAudioAndVideo) && BandwidthLimits.Contains(Electra::EStreamType::Video))
	{
		OutHeaders.Object.Emplace(FString::Printf(TEXT("tpb=(%d;v)"), BandwidthLimits[Electra::EStreamType::Video].Limit / 1000));
	}
	else if (InObject == EObjectType::AudioOnly && BandwidthLimits.Contains(Electra::EStreamType::Audio))
	{
		OutHeaders.Object.Emplace(FString::Printf(TEXT("tpb=(%d;a)"), BandwidthLimits[Electra::EStreamType::Audio].Limit / 1000));
	}
}




bool FCMCDHandler::BuildEvent(FReportElement& InOutReq, EEvents InEvent, int64 InTS, const FReportElement::FVars::FEventData::Frr* InRR)
{
	int64 ts = InTS < 0 ? (int64)(FDateTime::UtcNow().ToUnixTimestampDecimal() * 1000.0) : InTS;
	if (InOutReq.Type != FReportElement::EType::Event || !InOutReq.IsEventEnabled(InEvent))
	{
		return false;
	}
	// Make sure that the error event has an error to report as the `ec` key is required for it!
	if (InEvent == EEvents::k_e && InOutReq.Vars.RecentErrors.IsEmpty())
	{
		return false;
	}
	FReqHeaders hdrs;
	// br
	if (InOutReq.IsKeyEnabled(EKeys::k_br))
	{
		if (InRR)
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("br=(%d;%c)"), InRR->Bitrate / 1000, InRR->BitrateCode));
		}
		else if (CurrentlyActiveBandwidths.Contains(Electra::EStreamType::Video) && CurrentlyActiveBandwidths.Contains(Electra::EStreamType::Audio))
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("br=(%d;v %d;a)"), CurrentlyActiveBandwidths[Electra::EStreamType::Video] / 1000, CurrentlyActiveBandwidths[Electra::EStreamType::Audio] / 1000));
		}
		else if (CurrentlyActiveBandwidths.Contains(Electra::EStreamType::Video))
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("br=(%d;v)"), CurrentlyActiveBandwidths[Electra::EStreamType::Video] / 1000));
		}
		else if (CurrentlyActiveBandwidths.Contains(Electra::EStreamType::Audio))
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("br=(%d;a)"), CurrentlyActiveBandwidths[Electra::EStreamType::Audio] / 1000));
		}
	}
	// ts (mandatory)
	hdrs.Status.Emplace(FString::Printf(TEXT("ts=%lld"), (long long int)ts));
	// e (mandatory)
	auto EventName = [](EEvents e) -> const TCHAR*
	{
		switch(e)
		{
			#define EVT(E) case EEvents::k_##E: return TEXT(#E)
				EVT(abs); EVT(abe); EVT(ae); EVT(as); EVT(b); EVT(bc); EVT(c);
				EVT(ce); EVT(e); EVT(h); EVT(m); EVT(pc); EVT(pe); EVT(pr);
				EVT(ps); EVT(rr); EVT(sk);EVT(t); EVT(um);
				default: return TEXT("und");
			#undef EVT
		}
	};
	hdrs.Status.Emplace(FString::Printf(TEXT("e=%s"), EventName(InEvent)));

	// bl
	Add_BufferLevel(hdrs, EObjectType::MuxedAudioAndVideo, InOutReq);
	// cid, ec, ltc, msd, pb, pr, pt, sf, sid, sn, st, sta, su, v
	Add_common(hdrs, InOutReq);
	// send `bs` only without `ot` !
	if (!InRR)
	{
		Add_bs(hdrs, EObjectType::MuxedAudioAndVideo, InOutReq);
	}
	// bsa, bsd, bsda, dfa, lb, tb, tbl, tpb
	Add_bsa(hdrs, InOutReq);
	Add_bsd(hdrs, InOutReq);
	Add_bsda(hdrs, InOutReq);
	Add_dfa(hdrs, EObjectType::MuxedAudioAndVideo, InOutReq);
	Add_lb(hdrs, InOutReq, FRequestObjectInfo());
	Add_tb(hdrs, InOutReq, FRequestObjectInfo());
	Add_tbl(hdrs, EObjectType::MuxedAudioAndVideo, InOutReq);
	if (InRR && (InRR->BitrateCode == TCHAR('v') || InRR->BitrateCode == TCHAR('a') || InRR->BitrateCode == TCHAR('c')))
	{
		Add_tpb(hdrs, EObjectType::MuxedAudioAndVideo, InOutReq);
	}

	// mtp
	if (PlayerSessionServices->GetStreamSelector())
	{
		const int32 mtp = (int32)(((PlayerSessionServices->GetStreamSelector()->GetAverageBandwidth() + 50000) / 100000) * 100);
		Add_mtp(hdrs, InOutReq, mtp);
	}

	// For response received: ot, rc, ttfb, ttfbb, ttlb, url
	if (InRR)
	{
		Add_ot(hdrs, InOutReq, *InRR->ot);

		// rc
		if (InEvent == EEvents::k_rr && InOutReq.IsKeyEnabled(EKeys::k_rc))
		{
			int32 rc = InRR->ResponseCode < 0 ? 0 : InRR->ResponseCode;
			hdrs.Object.Emplace(FString::Printf(TEXT("rc=%d"), rc));
		}
		// ttfb
		if (InEvent == EEvents::k_rr && InOutReq.IsKeyEnabled(EKeys::k_ttfb))
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("ttfb=%lld"), (long long int) InRR->TimeToFirstByte));
		}
		// ttfbb
		if (InEvent == EEvents::k_rr && InOutReq.IsKeyEnabled(EKeys::k_ttfbb))
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("ttfbb=%lld"), (long long int) InRR->TimeToFirstBodyByte));
		}
		// ttlb
		if (InEvent == EEvents::k_rr && InOutReq.IsKeyEnabled(EKeys::k_ttlb))
		{
			hdrs.Object.Emplace(FString::Printf(TEXT("ttlb=%lld"), (long long int) InRR->TimeToLastByte));
		}
		// url
		if (InOutReq.IsKeyEnabled(EKeys::k_url))
		{
			// The format of the URL depends on the configuration of this reporting element.
			FString url(InRR->RequestURL);
			if (InOutReq.Vars.EventData->UrlMode != FReportElement::FVars::FEventData::EUrlMode::Full)
			{
				FURL_RFC3986 u;
				if (u.Parse(url))
				{
					switch(InOutReq.Vars.EventData->UrlMode)
					{
						case FReportElement::FVars::FEventData::EUrlMode::FullNQ:
						{
							url = u.Get(false, false);
							break;
						}
						case FReportElement::FVars::FEventData::EUrlMode::Path:
						{
							url = u.GetPath(true, false);
							break;
						}
						case FReportElement::FVars::FEventData::EUrlMode::PathNQ:
						{
							url = u.GetPath(false, false);
							break;
						}
						case FReportElement::FVars::FEventData::EUrlMode::Base:
						{
							url = u.GetLastPathComponent();
							break;
						}
						case FReportElement::FVars::FEventData::EUrlMode::BaseQ:
						{
							if (u.GetQuery().IsEmpty())
							{
								url = u.GetLastPathComponent();
							}
							else
							{
								url = FString::Printf(TEXT("%s?%s"), *u.GetLastPathComponent(), *u.GetQuery());
							}
							break;
						}
						default:
						{
							break;
						}
					}
				}
				else
				{
					url.Empty();
				}

			}
			if (!url.IsEmpty())
			{
				FString escUrl = FString(TEXT("\"")) + url.ReplaceQuotesWithEscapedQuotes() + FString(TEXT("\""));
				hdrs.Object.Emplace(FString::Printf(TEXT("url=%s"), *escUrl));
			}
		}
	}

	// Now construct the single line of event parameters from the collected headers.
	// This is like creating the single query parameter, except no escaping needs to be performed.
	hdrs.Request.Append(MoveTemp(hdrs.Object));
	hdrs.Request.Append(MoveTemp(hdrs.Status));
	hdrs.Request.Append(MoveTemp(hdrs.Session));
	if (hdrs.Request.Num())
	{
		hdrs.Request.Sort();
		InOutReq.Vars.EventData->AddEventLine(MakeList(hdrs.Request));
	}
	return true;
}
void FCMCDHandler::BuildEvent(EEvents InEvent, const FReportElement::FVars::FEventData::Frr* InRR)
{
	int64 ts = InRR ? InRR->StartTimeUTC : (int64)(FDateTime::UtcNow().ToUnixTimestampDecimal() * 1000.0);
	for(auto& Req : ReportElements)
	{
		BuildEvent(*Req, InEvent, ts, InRR);
	}
}


void FCMCDHandler::Evt_bc()
{
	if (!IsEnabled())
	{
		return;
	}
	BuildEvent(EEvents::k_bc);
}

void FCMCDHandler::Evt_e(const FReportElement::FVars::FEventData::Frr* InRR)
{
	if (!IsEnabled())
	{
		return;
	}
	BuildEvent(EEvents::k_e, InRR);
}

void FCMCDHandler::Evt_ps()
{
	if (!IsEnabled())
	{
		return;
	}
	BuildEvent(EEvents::k_ps);
}

void FCMCDHandler::Evt_rr(const FReportElement::FVars::FEventData::Frr& InRR)
{
	if (!IsEnabled())
	{
		return;
	}
	BuildEvent(EEvents::k_rr, &InRR);
}



void FCMCDHandler::ResponseReceived(const Metrics::FSegmentDownloadStats& InSegmentDownloadStats)
{
	if (InSegmentDownloadStats.bIsCachedResponse)
	{
		return;
	}
	FReportElement::FVars::FEventData::Frr rr;
	rr.RequestURL = InSegmentDownloadStats.InitialURL.URL;
	rr.StartTimeUTC = (int64) (InSegmentDownloadStats.DownloadStartTimeUTC * 1000.0);
	rr.TimeToFirstByte = (int64) (InSegmentDownloadStats.TimeToResponse * 1000.0);
	rr.TimeToFirstBodyByte = (int64) (InSegmentDownloadStats.TimeToFirstByte * 1000.0);
	rr.TimeToLastByte = (int64) (InSegmentDownloadStats.TimeToDownload * 1000.0);
	rr.ResponseCode = InSegmentDownloadStats.HTTPStatusCode;
	rr.Bitrate = InSegmentDownloadStats.Bitrate;
	rr.BitrateCode =  InSegmentDownloadStats.StreamType == Electra::EStreamType::Video ? TCHAR('v') :
					  InSegmentDownloadStats.StreamType == Electra::EStreamType::Audio ? TCHAR('a') :
					  InSegmentDownloadStats.StreamType == Electra::EStreamType::Subtitle ? TCHAR('c') : TCHAR('o');
	switch(InSegmentDownloadStats.SegmentType)
	{
		default: rr.ot = TEXT("o"); break;
		case Metrics::ESegmentType::PlaylistElement: rr.ot = TEXT("m"); break;
		case Metrics::ESegmentType::Init: rr.ot = TEXT("i"); break;
		case Metrics::ESegmentType::Media: rr.ot = InSegmentDownloadStats.StreamType == Electra::EStreamType::Video ? TEXT("v") :
												   InSegmentDownloadStats.StreamType == Electra::EStreamType::Audio ? TEXT("a") :
												   InSegmentDownloadStats.StreamType == Electra::EStreamType::Subtitle ? TEXT("c") : TEXT("o");
												   break;
	}
	if (!InSegmentDownloadStats.bWasSuccessful && /*!InSegmentDownloadStats.bWasAborted &&*/ !InSegmentDownloadStats.FailureReason.IsEmpty())
	{
		FString EscMsg = FString(TEXT("\"")) + InSegmentDownloadStats.FailureReason.ReplaceQuotesWithEscapedQuotes() + FString(TEXT("\""));
		for(auto &Re : ReportElements)
		{
			if (Re->IsEventEnabled(EEvents::k_e))
			{
				Re->Vars.Lock();
				Re->Vars.RecentErrors.Emplace(EscMsg);
				Re->Vars.Unlock();
			}
		}
		Evt_e(&rr);
	}
	Evt_rr(rr);
}



void FCMCDHandler::ReportOpenSource(const FString& InURL)
{
	double Now = FPlatformTime::Seconds();
	Vars.Reset();
	Vars.StartTime = Now;
}

void FCMCDHandler::ReportReceivedMainPlaylist(const FString& InEffectiveURL) { }
void FCMCDHandler::ReportReceivedPlaylists() { }
void FCMCDHandler::ReportTracksChanged() { }
void FCMCDHandler::ReportPlaylistDownload(const Metrics::FPlaylistDownloadStats& InPlaylistDownloadStats) { }
void FCMCDHandler::ReportBufferingStart(Metrics::EBufferingReason InBufferingReason)
{
	if (!PlayerSessionServices->GetPlayerARBControl())
	{
		return;
	}
	IPlayerABRLiveControl::FABRBufferStats bsV, bsA;
	PlayerSessionServices->GetPlayerARBControl()->ABRGetStreamBufferStats(bsV, Electra::EStreamType::Video);
	PlayerSessionServices->GetPlayerARBControl()->ABRGetStreamBufferStats(bsA, Electra::EStreamType::Audio);
	// Remember the maximum buffer duration for `tbl`.
	if (bsV.MaxBufferContentDuration.IsValid())
	{
		MaxBufferDurationVideo.SetFromMilliseconds(((bsV.MaxBufferContentDuration.GetAsMilliseconds() + 50) / 100) * 100);
	}
	if (bsA.MaxBufferContentDuration.IsValid())
	{
		MaxBufferDurationAudio.SetFromMilliseconds(((bsA.MaxBufferContentDuration.GetAsMilliseconds() + 50) / 100) * 100);
	}

	if (InBufferingReason == Metrics::EBufferingReason::Initial)
	{
		Evt_ps();
	}
	if (InBufferingReason == Metrics::EBufferingReason::Seeking)
	{
		Vars.bIsStartup = true;
		Vars.State = EState::Seeking;
		Evt_ps();
	}
	else if (InBufferingReason == Metrics::EBufferingReason::Rebuffering)
	{
		Vars.bIsStartup = true;
		Vars.State = EState::Rebuffering;
		Vars.RebufferingStartTime = FPlatformTime::Seconds();
		Vars.RebufferingStreamType = Electra::EStreamType::Unsupported;
		if (bsV.PlayableContentDuration.GetAsMilliseconds() < 100)
		{
			Vars.RebufferingStreamType = Electra::EStreamType::Video;
			++Vars.NumRebufferingsVideo;
		}
		else if (bsA.PlayableContentDuration.GetAsMilliseconds() < 100)
		{
			Vars.RebufferingStreamType = Electra::EStreamType::Audio;
			++Vars.NumRebufferingsAudio;
		}
		Evt_ps();
	}
}

void FCMCDHandler::ReportBufferingEnd(Metrics::EBufferingReason InBufferingReason)
{
	// After any type of buffering this is not the startup phase any more.
	Vars.bIsStartup = false;
	Vars.State = Vars.bIsPlaying ? EState::Playing : EState::Paused;

	double RebufferDuration = FPlatformTime::Seconds() - Vars.RebufferingStartTime;
	Vars.RebufferingStartTime = 0.0;
	if (Vars.RebufferingStreamType == Electra::EStreamType::Video)
	{
		Vars.TotalRebufferingDurationVideo += RebufferDuration;
		Vars.RebufferingDurationsVideoMillis.Add((uint32)(RebufferDuration * 1000.0));
	}
	else if (Vars.RebufferingStreamType == Electra::EStreamType::Audio)
	{
		Vars.TotalRebufferingDurationAudio += RebufferDuration;
		Vars.RebufferingDurationsAudioMillis.Add((uint32)(RebufferDuration * 1000.0));
	}
	Evt_ps();
}

void FCMCDHandler::ReportBandwidth(int64 InEffectiveBps, int64 InThroughputBps, double InLatencyInSeconds) { }
void FCMCDHandler::ReportBufferUtilization(const Metrics::FBufferStats& InBufferStats) { }
void FCMCDHandler::ReportSegmentDownload(const Metrics::FSegmentDownloadStats& InSegmentDownloadStats) { }
void FCMCDHandler::ReportLicenseKey(const Metrics::FLicenseKeyStats& InLicenseKeyStats) { }
void FCMCDHandler::ReportVideoQualityChange(int32 InNewBitrate, int32 InPreviousBitrate, bool bInIsDrasticDownswitch)
{
	if (InPreviousBitrate)
	{
		Evt_bc();
	}
}
void FCMCDHandler::ReportAudioQualityChange(int32 InNewBitrate, int32 InPreviousBitrate, bool bInIsDrasticDownswitch)
{
	if (InPreviousBitrate)
	{
		Evt_bc();
	}
}
void FCMCDHandler::ReportDataAvailabilityChange(const Metrics::FDataAvailabilityChange& InDataAvailability)
{
	if (InDataAvailability.StreamType == Electra::EStreamType::Video && InDataAvailability.Availability == Metrics::FDataAvailabilityChange::EAvailability::DataNotAvailable)
	{
		Vars.CurrentRenderBitrateVideo = 0;
		CurrentlyActiveBandwidths.Remove(Electra::EStreamType::Video);
	}
	else if (InDataAvailability.StreamType == Electra::EStreamType::Audio && InDataAvailability.Availability == Metrics::FDataAvailabilityChange::EAvailability::DataNotAvailable)
	{
		Vars.CurrentRenderBitrateAudio = 0;
		CurrentlyActiveBandwidths.Remove(Electra::EStreamType::Audio);
	}
}
void FCMCDHandler::ReportDecodingFormatChange(const FCodecTypeFormat& InNewDecodingFormat)
{
	if (InNewDecodingFormat.Type == FCodecTypeFormat::EType::Video)
	{
		Vars.CurrentRenderBitrateVideo = InNewDecodingFormat.Bitrate;
	}
	else if (InNewDecodingFormat.Type == FCodecTypeFormat::EType::Audio)
	{
		Vars.CurrentRenderBitrateAudio = InNewDecodingFormat.Bitrate;
	}
}
void FCMCDHandler::ReportPrerollStart() { }
void FCMCDHandler::ReportPrerollEnd() { }
void FCMCDHandler::ReportPlaybackStart()
{
	if (Vars.MediaStartDelay < 0.0)
	{
		double Now = FPlatformTime::Seconds();
		Vars.MediaStartDelay = Now - Vars.StartTime;
		// Set the delay with each reporting element so it can be handled individually.
		for(auto &Re : ReportElements)
		{
			Re->Vars.Lock();
			Re->Vars.MediaStartDelay = Vars.MediaStartDelay;
			Re->Vars.Unlock();
		}
	}
}
void FCMCDHandler::ReportPlaybackPaused()
{
	Vars.State = Vars.State == EState::FatalError ? EState::FatalError : EState::Paused;
	Vars.bIsPlaying = false;
	Evt_ps();
}
void FCMCDHandler::ReportPlaybackResumed()
{
	Vars.State = Vars.State == EState::FatalError ? EState::FatalError : EState::Playing;
	Vars.bIsPlaying = true;
	Evt_ps();
}
void FCMCDHandler::ReportPlaybackEnded()
{
	Vars.State = Vars.State == EState::FatalError ? EState::FatalError : EState::Ended;
	Vars.bIsPlaying = false;
	Vars.bHasEnded = true;
	Evt_ps();
}
void FCMCDHandler::ReportJumpInPlayPosition(const FTimeValue& InToNewTime, const FTimeValue& InFromTime, Metrics::ETimeJumpReason InTimejumpReason) { }
void FCMCDHandler::ReportPlaybackStopped()
{
	if (Vars.State != EState::Ended && Vars.State != EState::FatalError)
	{
		Vars.State = EState::Quit;
		Evt_ps();
	}
}
void FCMCDHandler::ReportSeekCompleted() { }
void FCMCDHandler::ReportMediaMetadataChanged(TSharedPtrTS<FMetadataParser> InMetadata) { }
void FCMCDHandler::ReportError(const FString& InErrorReason)
{
	// An error is always fatal. Playback will end.
	// Set the fatal state now so it gets reflected in the error event immediately.
	Vars.State = EState::FatalError;
	BuildErrorEvent(InErrorReason);
	// Because there is a state change, create an event for that, too.
	Evt_ps();
}
void FCMCDHandler::ReportLogMessage(IInfoLog::ELevel InLogLevel, const FString& InLogMessage, int64 InPlayerWallclockMilliseconds)
{
	if (InLogLevel == IInfoLog::ELevel::Error)
	{
		BuildErrorEvent(InLogMessage);
	}
}
void FCMCDHandler::ReportVideoFrameStats(const Metrics::FFrameStats& InFrameStats)
{
	Vars.NumDroppedVideoFrames = InFrameStats.NumDropped;
}
void FCMCDHandler::ReportAudioFrameStats(const Metrics::FFrameStats& InFrameStats) { }


void FCMCDHandler::BuildErrorEvent(const FString& InMsg)
{
	FString EscMsg = FString(TEXT("\"")) + InMsg.ReplaceQuotesWithEscapedQuotes() + FString(TEXT("\""));
	for(auto &Re : ReportElements)
	{
		// Only add if the error event is enabled, otherwise the error list will not be consumed and start to accumulate.
		if (Re->IsEventEnabled(EEvents::k_e))
		{
			Re->Vars.Lock();
			Re->Vars.RecentErrors.Emplace(EscMsg);
			Re->Vars.Unlock();
		}
	}
	Evt_e();
}



void FCMCDHandler::FReportElement::Handle(FCMCDHandler* InHandler, double InNow, bool bInIsFinal)
{
	if (Type != FReportElement::EType::Event || !Vars.EventData.IsValid())
	{
		return;
	}
	// If there was a fatal error during reporting we set this element to be undefined
	// so it will be ignored in all further requests.
	if (Vars.EventData->IsDisabled())
	{
		Type = FReportElement::EType::Undefined;
		return;
	}
	int32 NumEventsPending = Vars.EventData->GetNumEventLines();
	// Number of pending events exceeds batch size?
	bool bSendNow = NumEventsPending >= Vars.EventData->BatchSize;
	// Check if there is a reporting interval
	if (Vars.EventData->ReportInterval > 0.0 && (bInIsFinal || InNow >= Vars.EventData->LastHandlingTime + Vars.EventData->ReportInterval))
	{
		// Generate a periodic `t` event, if enabled.
		if (InHandler->BuildEvent(*this, EEvents::k_t, -1, nullptr))
		{
			++NumEventsPending;
		}

		// Even if we have no events to send right now we update the last sending time to stay in the update rhythm.
		Vars.EventData->LastHandlingTime = InNow;
		bSendNow |= NumEventsPending != 0;
	}
	if ((bSendNow && !Vars.EventData->IsSendInProgress()) || (Vars.EventData->RetryAtTime > 0.0 && InNow >= Vars.EventData->RetryAtTime))
	{
		Vars.EventData->SendReport();
	}
}

void FCMCDHandler::FReportElement::FVars::FEventData::SendReport()
{
	// Create the message body
	FString PostMsg;
	RetryAtTime = 0.0;
	EventLinesLock.Lock();
	int32 NumEventsPending = EventLinesToPost.Num();
	for(int32 i=0; i<NumEventsPending; ++i)
	{
		if (i)
		{
			PostMsg.AppendChar(TCHAR('\n'));
		}
		PostMsg.Append(EventLinesToPost[i]);
	}
	NumEventLinesCurrentlySending = NumEventsPending;
	EventLinesLock.Unlock();
	if (NumEventsPending == 0)
	{
		return;
	}

	// Create a reference to ourselves. Yes, this creates a circular reference on purpose
	// so this struct remains alive during the HTTP request even if the CMCD handler is destroyed.
	SelfRef = AsShared();

	// Create the HTTP request.
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> rh = FHttpModule::Get().CreateRequest();
	rh->OnProcessRequestComplete().BindThreadSafeSP(AsShared(), &FEventData::OnProcessRequestComplete);
	rh->SetVerb(TEXT("POST"));
	rh->SetContentAsString(MoveTemp(PostMsg));
	rh->SetURL(TargetHost);
	// Set high priority. As with all media requests this needs to go out with as little delay
	// as possible. The reporting server may be CMSD capable and make streaming decisions on
	// our behalf. Therefore the report needs to reach the server as quickly as possible.
	rh->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
	rh->SetPriority(EHttpRequestPriority::High);
	rh->SetHeader(TEXT("Content-Type"), TEXT("application/cmcd"));
	rh->SetHeader(TEXT("User-Agent"), IElectraHttpManager::GetDefaultUserAgent());
	if (!TargetAuthHeader.IsEmpty() && !TargetAuthValue.IsEmpty())
	{
		rh->SetHeader(TargetAuthHeader, TargetAuthValue);
	}
	RequestHandle = MoveTemp(rh);
	RequestHandle->ProcessRequest();
}

void FCMCDHandler::FReportElement::FVars::FEventData::OnProcessRequestComplete(FHttpRequestPtr InSourceHttpRequest, FHttpResponsePtr InHttpResponse, bool bInSucceeded)
{
	double Now = FPlatformTime::Seconds();

	// Reset the request handle. We do not need it any more and it is the same as `InSourceHttpRequest`,
	// so it is still referenced by the HTTP module.
	RequestHandle.Reset();

	// We also no longer need our self reference. When we get here the caller has created a valid TSharedPtr<> to
	// us from the TWeakPtr<> it has from the `OnProcessRequestComplete().BindThreadSafeSP(...)` so we are safe here.
	SelfRef.Reset();

	double RetryAfterSeconds = 0.0;
	bool bShallRetry = false;
	bool bShallDisable = false;

	// Successful?
	if (!bInSucceeded || !InHttpResponse.IsValid())
	{
		// Not successful means that there was a problem with the requst before we got any response.
		// Could be a timeout or a connection error. We will retry this up to two times.
		if (NumRetries < 2)
		{
			++NumRetries;
			RetryAfterSeconds = 3.0;
			bShallRetry = true;
		}
		else
		{
			bShallDisable = true;
		}
	}
	else if (!EHttpResponseCodes::IsOk(InHttpResponse->GetResponseCode()))
	{
		int32 rc = InHttpResponse->GetResponseCode();
		if (rc == 410 || NumRetries >= 2)
		{
			bShallDisable = true;
		}
		else if (rc == 429 || rc == 404 || rc == 500 || rc == 502 || rc == 503 || rc == 504)
		{
			++NumRetries;
			RetryAfterSeconds = NumRetries * 2;
			bShallRetry = true;
		}
		else
		{
			// Any other response code disables reporting to this target for now.
			bShallDisable = true;
		}
	}
	else
	{
		// Ok.
		NumRetries = 0;
		EventLinesLock.Lock();
		EventLinesToPost.RemoveAt(0, NumEventLinesCurrentlySending);
		int32 NumLinesRemaining = EventLinesToPost.Num();
		// If there are still unsent events with the CMCD handler gone we
		// send the rest as a retry.
		if (NumLinesRemaining && IsOrphaned())
		{
			// Send the remainder as if we had to do a retry.
			RetryAfterSeconds = 0.05;
			bShallRetry = true;
		}
		NumEventLinesCurrentlySending = 0;
		EventLinesLock.Unlock();
	}

	if (bShallRetry)
	{
		RetryAtTime = RetryAfterSeconds ? Now + RetryAfterSeconds : 0.0;
		// If we are orphaned we need to set up a timer, otherwise we let the
		// regular periodic handling handle this.
		if (IsOrphaned())
		{
			// Need to reestablish our self reference so we do not get destroyed when we return to the called.
			SelfRef = AsShared();
			TFunction<void(bool)> TimerFN = [That=SelfRef.ToWeakPtr()](bool bWasAbandoned)
			{
				if (auto This = That.Pin())
				{
					// Drop our self reference again in case `SendReport()` will not send anything.
					// We are locked here in `This` and are safe.
					This->SelfRef.Reset();
					if (!bWasAbandoned)
					{
						This->SendReport();
					}
				}
			};
			FMediaRunnable::EnqueueAsyncTaskWithDelay(MoveTemp(TimerFN), RetryAfterSeconds);
		}
	}
	else if (bShallDisable)
	{
		bIsDisabled = true;
		EventLinesLock.Lock();
		EventLinesToPost.Empty();
		EventLinesLock.Unlock();
	}
}


} // namespace Electra
