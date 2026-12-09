// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "Internationalization/Regex.h"
#include "HTTP/HTTPManager.h"
#include "MediaURLType.h"
#include "ParameterDictionary.h"
#include "Utilities/URLParser.h"
#include "StreamTypes.h"
#include "Player/AdaptiveStreamingPlayerMetrics.h"
#include "MediaStreamMetadata.h"
#include "Http.h"
#include <atomic>


namespace Electra
{

class IPlayerSessionServices;



/**
 * Common Media Client Data (CMCD) Handler
 *
 * This handler implements v2 of CTA-5004-B.
 */
class FCMCDHandler : public IAdaptiveStreamingPlayerMetrics
{
public:
	FCMCDHandler(IPlayerSessionServices* InPlayerSessionServices);
	virtual ~FCMCDHandler();

	enum class EStreamingFormat
	{
		// Upon requesting the main playlist it is not clear however if the
		// stream will be low latency or not, so the `ot=m` type can't reflect the low latency
		// version without externally provided means.
		Undefined,				// not known, used as a placeholder to omit the object type in requests
		HLS,
		DASH,
		SmoothStreaming,		// not supported
		HESP,					// not supported (new in v2)
		Other
	};

	enum class EStreamType
	{
		Undefined,
		VOD,
		Live,
		LowLatencyLive			// v2
	};

	enum class EObjectType
	{
		Undefined,				// not known, used as a placeholder to omit the object type in requests
		ManifestOrPlaylist,		// 'm'
		AudioOnly,				// 'a'
		VideoOnly,				// 'v'
		MuxedAudioAndVideo,		// 'av'
		InitSegment,			// 'i'		(probably also to be used for the index segment)
		CaptionOrSubtitle,		// 'c'
		TimedTextTrack,			// 'tt'
		CryptoKeyLicenseOrCert,	// 'k'
		Other					// 'o'
	};

	enum class ERequestType
	{
		// filtered by `@includeInRequests`: "segment"
		InitSegment,
		IndexSegment,
		Segment,
		// filtered by `@includeInRequests`: "playlist"
		FirstPlaylist,
		Playlist,
		PlaylistUpdate,
		// filtered by `@includeInRequests`: "steering"
		Steering,
		// filtered by `@includeInRequests`: "other"
		Other,					// Callback, Chaining, Fallback, Sideload, XLink
		// filtered by `@includeInRequests`: "drm"
		DRM
	};

	static const TCHAR* IncludeInRequests_Segment() { return TEXT("segment"); }
	static const TCHAR* IncludeInRequests_FirstPlaylist() { return TEXT("firstplaylist"); }
	static const TCHAR* IncludeInRequests_Playlist() { return TEXT("playlist"); }
	static const TCHAR* IncludeInRequests_Steering() { return TEXT("steering"); }
	static const TCHAR* IncludeInRequests_Other() { return TEXT("other"); }
	static const TCHAR* IncludeInRequests_DRM() { return TEXT("drm"); }

	static const TCHAR* Key_CmcdArray() { return TEXT("cmcd"); }
	static const TCHAR* Key_ContentId() { return TEXT("contentID"); }
	static const TCHAR* Key_SessionId() { return TEXT("sessionID"); }
	static const TCHAR* Key_Type() { return TEXT("type"); }
	static const TCHAR* Key_Version() { return TEXT("v"); }
	static const TCHAR* Key_IncludeInRequests() { return TEXT("include"); }
	static const TCHAR* Key_CDNs() { return TEXT("cdns"); }
	static const TCHAR* Key_AdaptationSets() { return TEXT("adaptationsets"); }
	static const TCHAR* Key_Mode() { return TEXT("mode"); }
	static const TCHAR* Key_Keys() { return TEXT("keys"); }
	static const TCHAR* Key_Events() { return TEXT("events"); }
	static const TCHAR* Key_Target() { return TEXT("target"); }
	static const TCHAR* Key_Batchsize() { return TEXT("batchsize"); }
	static const TCHAR* Key_Interval() { return TEXT("interval"); }
	static const TCHAR* Key_Authorization() { return TEXT("authorization"); }
	static const TCHAR* Key_Urlfilter() { return TEXT("urlfilter"); }

	static const TCHAR* KV_request() { return TEXT("request"); }
	static const TCHAR* KV_headers() { return TEXT("headers"); }
	static const TCHAR* KV_query() { return TEXT("query"); }
	static const TCHAR* KV_event() { return TEXT("event"); }


	/**
	 * Returns true if CMCD is enabled for this session, false if not.
	 */
	bool IsEnabled();

	/**
	 * Called periodically, preferably once per gameloop, to handle reporting intervals.
	 */
	void PeriodicHandle();

	/**
	 * Initialize the CMCD handler after creating it.
	 */
	void Initialize(const FString& InContentID, const FString& InSessionID, const FString& InConfiguration);


	/**
	 * Returns `true` when the initial configuration, either implicitly or by stream format defaults,
	 * allows to use parameters provided by the playlist.
	 * In that case construct a configuration structure from the parameters in the playlist and update
	 * the configuration.
	 */
	bool UseParametersFromPlaylist();

	/**
	 * If `UseParametersFromPlaylist()` returns `true` and the streaming format does not have a standardized
	 * way of conveying CMCD parameters, see if the playlist has a user data element of the name returned by
	 * this function and if so, assume it contains the CMCD configuration.
	 */
	FString UsePlaylistParametersFromKey();

	/**
	 * Update the initial configuration with this new config.
	 */
	void UpdateParameters(const FString& InUpdatedConfiguration);


	/**
	 * Set the streaming format. This should be done at least once before or after calling `Initialize()`.
	 * If the precise sub-format is only known after loading the playlist, call this method again with the
	 * final determined format.
	 */
	void SetStreamingFormat(EStreamingFormat InStreamingFormat);

	/**
	 * Set the stream type. This is not bound to change during playback (but it could, if Live turns into VoD)
	 * and it is simpler to set it once instead of providing it in every `FRequestObjectInfo` (see below).
	 */
	void SetStreamType(EStreamType InStreamType);

	/**
	 * Sets the lowest and highest bitrates of a media type this platform is allowed to play.
	 */
	void SetPlayableBitrateRange(Electra::EStreamType InStreamType, int32 InLowestBitrate, int32 InHighestBitrate);

	/**
	 * Sets a bandwidth limit and the reason why of a media type this platform is currently allowed to play.
	 */
	void SetBandwidthLimit(Electra::EStreamType InStreamType, int32 InLimitedBitrate, const FString& InReason);


	/**
	 * Request object information that can not be obtained through metrics listeners
	 * and need to be provided on the side.
	 */
	struct FRequestObjectInfo
	{
		struct FNextObjectRequest
		{
			FString URL;
			FString Range;
		};

		// Internal media stream type for index and init segment where the `ot` is only `i` and not `a`,`v` or `av`.
		TOptional<Electra::EStreamType> MediaStreamType;

		TOptional<int32> EncodedBitrate;					// `br`
		TOptional<int32> ObjectDuration;					// `d`
		TOptional<int32> Deadline;							// `dl`
		TArray<FNextObjectRequest> NextObjectRequest;		// `nor` and `nrr`
		TOptional<int32> RequestedMaximumThroughput;		// `rtp`
	};



	/**
	 * Modifies the request headers or URL of the given request to include the CMCD metrics.
	 */
	void SetupRequestObject(ERequestType InRequestType, EObjectType InObject /* 'ot' */, FString& InOutRequestURL, TArray<HTTP::FHTTPHeader>& InOutRequestHeaders, const FString& InCDNId, const FRequestObjectInfo& InObjectInfo);

	/**
	 * Removes a `CMCD` query parameter from the URL.
	 */
	FString RemoveParamsFromURL(FString InURL);

	/**
	 * Reports the completion of a download request.
	 * This is to be used instead of `ReportSegmentDownload()` which does not receive
	 * initialization segment downloads.
	 */
	void ResponseReceived(const Metrics::FSegmentDownloadStats& InSegmentDownloadStats);


private:
	void ReportOpenSource(const FString& InURL) override;
	void ReportReceivedMainPlaylist(const FString& InEffectiveURL) override;
	void ReportReceivedPlaylists() override;
	void ReportTracksChanged() override;
	void ReportPlaylistDownload(const Metrics::FPlaylistDownloadStats& InPlaylistDownloadStats) override;
	void ReportBufferingStart(Metrics::EBufferingReason InBufferingReason) override;
	void ReportBufferingEnd(Metrics::EBufferingReason InBufferingReason) override;
	void ReportBandwidth(int64 InEffectiveBps, int64 InThroughputBps, double InLatencyInSeconds) override;
	void ReportBufferUtilization(const Metrics::FBufferStats& InBufferStats) override;
	void ReportSegmentDownload(const Metrics::FSegmentDownloadStats& InSegmentDownloadStats) override;
	void ReportLicenseKey(const Metrics::FLicenseKeyStats& InLicenseKeyStats) override;
	void ReportVideoQualityChange(int32 InNewBitrate, int32 InPreviousBitrate, bool bInIsDrasticDownswitch) override;
	void ReportAudioQualityChange(int32 InNewBitrate, int32 InPreviousBitrate, bool bInIsDrasticDownswitch) override;
	void ReportDataAvailabilityChange(const Metrics::FDataAvailabilityChange& InDataAvailability) override;
	void ReportDecodingFormatChange(const FCodecTypeFormat& InNewDecodingFormat) override;
	void ReportPrerollStart() override;
	void ReportPrerollEnd() override;
	void ReportPlaybackStart() override;
	void ReportPlaybackPaused() override;
	void ReportPlaybackResumed() override;
	void ReportPlaybackEnded() override;
	void ReportJumpInPlayPosition(const FTimeValue& InToNewTime, const FTimeValue& InFromTime, Metrics::ETimeJumpReason InTimejumpReason) override;
	void ReportPlaybackStopped() override;
	void ReportSeekCompleted() override;
	void ReportMediaMetadataChanged(TSharedPtrTS<FMetadataParser> InMetadata) override;
	void ReportError(const FString& InErrorReason) override;
	void ReportLogMessage(IInfoLog::ELevel InLogLevel, const FString& InLogMessage, int64 InPlayerWallclockMilliseconds) override;
	void ReportVideoFrameStats(const Metrics::FFrameStats& InFrameStats) override;
	void ReportAudioFrameStats(const Metrics::FFrameStats& InFrameStats) override;

	enum class EKeys : uint8
	{
		// Version 1
		k_br,				// encoded bitrate
		k_bl,				// buffer length
		k_bs,				// buffer starvation
		k_d,				// object duration
		k_cid,				// content id
		k_dl,				// deadline
		k_mtp,				// measured throughput
		k_nor,				// next object request
		k_nrr,				// next object request range (v1 only)
		k_ot,				// object type
		k_pr,				// playback rate
		k_rtp,				// requested maximum throughput
		k_sf,				// streaming format
		k_sid,				// session id
		k_st,				// stream type
		k_su,				// startup
		k_tb,				// top encoded bitrate
		k_v,				// version
		// Version 2
		k_ab,				// aggregate encoded bitrate			(not sent as we know the individual track bitrates)
		k_bg,				// backgrounded							(not supported)
		k_bsa,				// buffer starvation absolute
		k_bsd,				// buffer starvation duration
		k_bsda,				// buffer starvation duration absolute
		k_cen,				// custom event name
		k_cmsdd,			// CMSD dynamic header					(not supported)
		k_cmsds,			// CMSD static header					(not supported)
		k_cs,				// content signature					(not supported)
		k_dfa,				// dropped frames absolute
		k_e,				// event
		k_ec,				// player error code
		k_h,				// hostname
		k_lab,				// lowest aggregated encoded bitrate	(not sent as we know the individual track bitrates)
		k_lb,				// lowest encoded bitrate
		k_ltc,				// live stream latency
		k_msd,				// media start delay
		k_nr,				// not rendered							(not supported)
		k_pb,				// playhead bitrate
		k_pt,				// playhead time
		k_rc,				// response code
		k_smrt,				// SMRT data header						(not supported)
		k_sn,				// sequence number
		k_sta,				// state
		k_tab,				// top aggregated encoded bitrate		(not sent as we know the individual track bitrates)
		k_tbl,				// target buffer length
		k_tpb,				// top playable bitrate
		k_ts,				// timestamp
		k_ttfb,				// time to first byte
		k_ttfbb,			// time to first body byte
		k_ttlb,				// time to last byte
		k_url,				// request url
	};


	/**
	 * Player events CMCD listens to to dispatch reports.
	 * Not all events are generated by a media player or the engine and are thus not supported.
	 */
	enum class EEvents : uint8
	{
		k_abs,				// Ad break start			(not supported)
		k_abe,				// Ad break end				(not supported)
		k_ae,				// Ad end					(not supported)
		k_as,				// Ad start					(not supported)
		k_b,				// Background mode			(not supported)
		k_bc,				// Bitrate change
		k_c,				// Content ID changed		(not supported, CID is fixed per session)
		k_ce,				// Custom event				(not supported)
		k_e,				// Error
		k_h,				// Hostname changed			(not supported)
		k_m,				// Mute						(not supported)
		k_pc,				// Player collapse			(not supported)
		k_pe,				// Player expand			(not supported)
		k_pr,				// Playback rate change		(not supported; changes frequently to maintain latency)
		k_ps,				// Play state change
		k_rr,				// Response received
		k_sk,				// Skip						(not supported)
		k_t,				// Time interval
		k_um,				// Unmute					(not supported)
	};


	struct FReportElement
	{
		enum class EType
		{
			Undefined,
			Request,
			Event
		};
		enum EMode
		{
			Undefined,
			Headers,		// For request type only
			Query,			// For request type only
			Body			// For event type only
		};
		EType Type = EType::Undefined;
		int32 Version = 0;
		TArray<FString> Hosts;
		TArray<FString> CDNs;
		TArray<TUniquePtr<FRegexPattern>> HostRegexPatterns;
		FString ContentID;
		FString SessionID;
		EMode Mode = EMode::Undefined;
		uint64 EnabledKeys = 0;
		uint64 EnabledEvents = 0;
		int32 EnabledRequestTypes = 0;
		void EnableKey(EKeys InKey)
		{
			EnabledKeys |= (uint64)1 << (uint32)InKey;
		}
		void DisableKey(EKeys InKey)
		{
			EnabledKeys &= ~((uint64)1 << (uint32)InKey);
		}
		bool IsKeyEnabled(EKeys InKey) const
		{
			return !!(EnabledKeys & ((uint64)1 << (uint32)InKey));
		}

		void EnableEvent(EEvents InEvent)
		{
			EnabledEvents |= (uint64)1 << (uint32)InEvent;
		}
		bool IsEventEnabled(EEvents InEvent) const
		{
			return !!(EnabledEvents & ((uint64)1 << (uint32)InEvent));
		}

		void EnableRequestType(ERequestType InType)
		{
			EnabledRequestTypes |= 1 << (int32)InType;
		}
		void DisableRequestType(ERequestType InType)
		{
			EnabledRequestTypes &= ~(1 << (int32)InType);
		}
		bool IsRequestTypeEnabled(ERequestType InType) const
		{
			return !!(EnabledRequestTypes & (1 << (int32)InType));
		}

		void Handle(FCMCDHandler* InHandler, double InNow, bool bInIsFinal);

		struct FVars
		{
			// Event mode
			struct FEventData : public TSharedFromThis<FEventData, ESPMode::ThreadSafe>
			{
				enum class EUrlMode
				{
					Full,
					FullNQ,
					Path,
					PathNQ,
					Base,
					BaseQ
				};

				struct Frr
				{
					FString RequestURL;
					FString ot;
					int64 StartTimeUTC = 0;
					int64 TimeToFirstByte = 0;
					int64 TimeToFirstBodyByte = 0;
					int64 TimeToLastByte = 0;
					int32 ResponseCode = 0;
					int32 Bitrate = 0;
					TCHAR BitrateCode = TCHAR('o');
				};
				void SetOrphaned()
				{
					bIsOrphaned = true;
				}
				bool IsOrphaned()
				{
					return bIsOrphaned;
				}
				bool IsDisabled()
				{
					return bIsDisabled;
				}
				bool IsSendInProgress()
				{
					FScopeLock lock(&EventLinesLock);
					return NumEventLinesCurrentlySending != 0;
				}
				void AddEventLine(FString&& InLine)
				{
					FScopeLock lock(&EventLinesLock);
					EventLinesToPost.Emplace(MoveTemp(InLine));
				}
				int32 GetNumEventLines()
				{
					FScopeLock lock(&EventLinesLock);
					return EventLinesToPost.Num();
				}
				void SendReport();
				void OnProcessRequestComplete(FHttpRequestPtr InSourceHttpRequest, FHttpResponsePtr InHttpResponse, bool bInSucceeded);

				// Configuration
				FString TargetHost;
				FString TargetAuthHeader;
				FString TargetAuthValue;
				double ReportInterval = 30.0;
				int32 BatchSize = 1;
				EUrlMode UrlMode = EUrlMode::Full;

				// Event reporting vars
				FCriticalSection EventLinesLock;
				TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> RequestHandle;
				TSharedPtr<FEventData, ESPMode::ThreadSafe> SelfRef;
				TArray<FString> EventLinesToPost;
				double LastHandlingTime = 0.0;
				double RetryAtTime = 0.0;
				int32 NumEventLinesCurrentlySending = 0;
				int32 NumRetries = 0;
				bool bIsOrphaned = false;
				bool bIsDisabled = false;
			};

			FVars()
			{
				Mutex = MakeShared<FCriticalSection, ESPMode::ThreadSafe>();
				EventData = MakeShared<FEventData, ESPMode::ThreadSafe>();
			}
			~FVars()
			{
				EventData.Reset();
				Mutex.Reset();
			}
			void Lock()
			{
				Mutex->Lock();
			}
			void Unlock()
			{
				Mutex->Unlock();
			}
			TSharedPtr<FCriticalSection, ESPMode::ThreadSafe> Mutex;
			TSharedPtr<FEventData, ESPMode::ThreadSafe> EventData;
			TArray<FString> RecentErrors;
			double MediaStartDelay = -1.0;
			uint32 NextN = 0;
		};
		mutable FVars Vars;
	};

	struct FBandwidths
	{
		int32 Lowest = 0;
		int32 Highest = 0;
	};

	enum class EState
	{
		Starting,		// 's'
		Playing,		// 'p'
		Seeking,		// 'k'
		Rebuffering,	// 'r'
		Paused,			// 'a'
		Ended,			// 'e'
		FatalError,		// 'f'
		Quit,			// 'q'
		Preloading,		// 'd'
	};

	IPlayerSessionServices* PlayerSessionServices = nullptr;
	FString ContentID;
	FString SessionID;
	FString PlatformID;
	FString PlaylistParamImportKey;
	bool bApplyPlaylistParams = true;
	bool bInitOk = false;

	EStreamingFormat StreamingFormat = EStreamingFormat::Undefined;
	EStreamType StreamType = EStreamType::Undefined;
	FCriticalSection ReportElementsLock;
	TArray<TSharedPtr<FReportElement, ESPMode::ThreadSafe>> ReportElements;
	FString PlatformKey;
	FString LimitReasonKey;
	TMap<Electra::EStreamType, FBandwidths> Bandwidths;
	TMap<Electra::EStreamType, int32> CurrentlyActiveBandwidths;
	struct FBandwidthLimit
	{
		FBandwidthLimit() = default;
		FBandwidthLimit(const FString& InReason, int32 InLimit)
			: Reason(InReason), Limit(InLimit)
		{}
		FString Reason;
		int32 Limit = 0;
	};
	TMap<Electra::EStreamType, FBandwidthLimit> BandwidthLimits;

	FTimeValue MaxBufferDurationVideo;
	FTimeValue MaxBufferDurationAudio;


	struct FVars
	{
		EState State = EState::Starting;
		bool bIsStartup = true;
		uint32 LastVideoRebufferCount = 0;
		uint32 LastAudioRebufferCount = 0;
		bool bIsPlaying = false;
		bool bHasEnded = false;
		uint64 NumDroppedVideoFrames = 0;
		int32 CurrentRenderBitrateVideo = 0;
		int32 CurrentRenderBitrateAudio = 0;
		double StartTime = -1.0;
		double MediaStartDelay = -1.0;
		double RebufferingStartTime = 0.0;
		Electra::EStreamType RebufferingStreamType = Electra::EStreamType::Unsupported;
		uint32 NumRebufferingsVideo = 0;
		uint32 NumRebufferingsAudio = 0;
		double TotalRebufferingDurationVideo = 0.0;
		double TotalRebufferingDurationAudio = 0.0;
		TArray<uint32> RebufferingDurationsVideoMillis;
		TArray<uint32> RebufferingDurationsAudioMillis;

		void Reset()
		{
			State = EState::Starting;
			bIsStartup = true;
			LastVideoRebufferCount = 0;
			LastAudioRebufferCount = 0;
			bIsPlaying = false;
			bHasEnded = false;
			NumDroppedVideoFrames = 0;
			CurrentRenderBitrateVideo = 0;
			CurrentRenderBitrateAudio = 0;
			StartTime = -1.0;
			MediaStartDelay = -1.0;
			RebufferingStartTime = 0.0;
			RebufferingStreamType = Electra::EStreamType::Unsupported;
			NumRebufferingsVideo = 0;
			NumRebufferingsAudio = 0;
			TotalRebufferingDurationVideo = 0.0;
			TotalRebufferingDurationAudio = 0.0;
			RebufferingDurationsVideoMillis.Empty();
			RebufferingDurationsAudioMillis.Empty();
		}
	};
	FVars Vars;

	struct FReqHeaders
	{
		TArray<FString> Request;
		TArray<FString> Object;
		TArray<FString> Status;
		TArray<FString> Session;
	};

	const TCHAR* GetOT(EObjectType InObject);
	const TCHAR* GetStreamTypeToken(const FRequestObjectInfo& InObjectInfo);

	static FString MakeList(const TArray<FString>& InList)
	{
		FString Result;
		for(int32 i=0,iMax=InList.Num(); i<iMax; ++i)
		{
			if (i)
			{
				Result.Append(TEXT(","));
			}
			Result.Append(InList[i]);
		}
		return Result;
	}


	enum class EInitFrom
	{
		GlobalConfig,
		Playlist
	};
	bool InitializeInternal(EInitFrom InInitFrom, const FString& InConfiguration);

	void HandleInternal(bool bFinalReport);

	void ApplyManifestOrPlaylist(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void ApplyGeneric(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void ApplyInitSegment(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void ApplyMediaSegment(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo, const FURL_RFC3986& InRequestHost);

	void ApplyReport(FURL_RFC3986& InOutRequestHost, const FReportElement& InParams, ERequestType InRequestType, EObjectType InObject, FString& InOutRequestURL, TArray<HTTP::FHTTPHeader>& InOutRequestHeaders, const FRequestObjectInfo& InObjectInfo);

	void Add_common(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_SegmentCommon(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_BufferLevel(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams);
	void Add_br(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_bl(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams, int32 InBufferLengthVideo, int32 InBufferLengthAudio);
	void Add_bs(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams);
	void Add_cid(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_d(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	//void Add_dl(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_mtp(FReqHeaders& OutHeaders, const FReportElement& InParams, int32 InMeasuredThroughput);
	void Add_nornrr(FReqHeaders& OutHeaders, const FURL_RFC3986& InRequestHost, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_ot(FReqHeaders& OutHeaders, const FReportElement& InParams, const TCHAR* InOT);
	void Add_pr(FReqHeaders& OutHeaders, const FReportElement& InParams, double InPlayRate);
	//void Add_rtp(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_sf(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_sid(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_st(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_su(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_tb(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_v(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_platform(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_limitreason(FReqHeaders& OutHeaders, const FReportElement& InParams);

	// Version 2 additions
	void Add_ec(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_ltc(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_msd(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_pb(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_pt(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_sn(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_sta(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_bsa(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_bsd(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_bsda(FReqHeaders& OutHeaders, const FReportElement& InParams);
	void Add_dfa(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams);
	void Add_lb(FReqHeaders& OutHeaders, const FReportElement& InParams, const FRequestObjectInfo& InObjectInfo);
	void Add_tbl(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams);
	void Add_tpb(FReqHeaders& OutHeaders, EObjectType InObject, const FReportElement& InParams);


	// Events
	void BuildEvent(EEvents InEvent, const FReportElement::FVars::FEventData::Frr* InRR=nullptr);
	bool BuildEvent(FReportElement& InOutElement, EEvents InEvent, int64 InTS, const FReportElement::FVars::FEventData::Frr* InRR);
	void BuildErrorEvent(const FString& InMsg);
	void Evt_bc();
	void Evt_e(const FReportElement::FVars::FEventData::Frr* InRR=nullptr);
	void Evt_ps();
	void Evt_rr(const FReportElement::FVars::FEventData::Frr& InRR);
};

} // namespace Electra
