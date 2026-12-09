// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Player/ABRRules/ABRVoD.h"
#include "Player/ABRRules/ABRStatisticTypes.h"
#include "Player/ABRRules/ABROptionKeynames.h"
#include "Player/AdaptivePlayerOptionKeynames.h"

#include "Player/Manifest.h"
#include "Utilities/Utilities.h"
#include "Utilities/URLParser.h"


/***************************************************************************************************************************************************/
#define ENABLE_CYCLE_CVAR 0

#if ENABLE_CYCLE_CVAR
#include "HAL/IConsoleManager.h"
static TAutoConsoleVariable<int32> CVarElectraABRVODCycle(
	TEXT("Electra.ABR.VoD.CycleQualities"),
	0,
	TEXT("Cycles through all quality levels even if not sustainable.\n")
	TEXT(" 0: do not cycle; 1 to n: cycle up to quality level n."),
	ECVF_Default);
static TAutoConsoleVariable<int32> CVarElectraABRVODFixedStream(
	TEXT("Electra.ABR.VoD.FixedStream"),
	0,
	TEXT("Forces use of a particular quality even if not sustainable.\n")
	TEXT(" 0: do not lock; 1 to n: lock to quality level n-1."),
	ECVF_Default);
#endif
/***************************************************************************************************************************************************/

namespace Electra
{

class FABROnDemand : public IABROnDemand
{
public:
	FABROnDemand(IABRInfoInterface* InInfo, EMediaFormatType InFormatType, EABRPresentationType InPresentationType);
	virtual ~FABROnDemand();

	FABRDownloadProgressDecision ReportDownloadProgress(const Metrics::FSegmentDownloadStats& SegmentDownloadStats) override;
	void ReportDownloadEnd(const Metrics::FSegmentDownloadStats& SegmentDownloadStats) override;
	void ReportBufferingStart(Metrics::EBufferingReason BufferingReason) override;
	void ReportBufferingEnd(Metrics::EBufferingReason BufferingReason) override;
	void ReportPlaybackPaused() override;
	void ReportPlaybackResumed() override;
	void ReportPlaybackEnded() override;

	void GetSwitchParams(FABRSwitchParams& OutSwitchParams) override;
	FTimeValue GetMinBufferTimeForPlayback(IAdaptiveStreamSelector::EMinBufferType InBufferingType, FTimeValue InDefaultMBT) override;
	IAdaptiveStreamSelector::FRebufferAction GetRebufferAction() override;
	IAdaptiveStreamSelector::EHandlingAction PeriodicHandle() override;
	void DebugPrint(void* pThat, void (*pPrintFN)(void* pThat, const char *pFmt, ...)) override;

	void RepresentationsChanged(EStreamType InStreamType, TSharedPtrTS<IManifest::IPlayPeriod> InCurrentPlayPeriod) override;
	void SetBandwidth(int64 bitsPerSecond) override;
	void SetForcedNextBandwidth(int64 bitsPerSecond, double minBufferTimeBeforePlayback) override;
	int64 GetLastBandwidth() override;
	int64 GetAverageBandwidth() override;
	int64 GetAverageThroughput() override;
	double GetAverageLatency() override;

	void PrepareStreamCandidateList(TArray<TSharedPtrTS<FABRStreamInformation>>& OutCandidates, EStreamType StreamType, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const FTimeValue& TimeNow) override;
	IAdaptiveStreamSelector::ESegmentAction EvaluateForError(TArray<TSharedPtrTS<FABRStreamInformation>>& InOutCandidates, EStreamType StreamType, FTimeValue& OutDelay, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const TSharedPtrTS<const IStreamSegment>& CurrentSegment, const FTimeValue& TimeNow) override;
	IAdaptiveStreamSelector::ESegmentAction EvaluateForQuality(TArray<TSharedPtrTS<FABRStreamInformation>>& InOutCandidates, EStreamType StreamType, FTimeValue& OutDelay, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const TSharedPtrTS<const IStreamSegment>& CurrentSegment, const FTimeValue& TimeNow) override;
	IAdaptiveStreamSelector::ESegmentAction PerformSelection(const TArray<TSharedPtrTS<FABRStreamInformation>>& InCandidates, EStreamType StreamType, FTimeValue& OutDelay, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const TSharedPtrTS<const IStreamSegment>& CurrentSegment, const FTimeValue& TimeNow) override;

private:
	struct FDecisionAttributes
	{
		int32 QualityIndex = 0;
		int32 Bitrate = 0;
		double BandwidthScore = 0.0;
		double EstimatedTimeToDownload = 0.0;
		bool bIsCandidate = false;
	};

	struct FQualityMetrics
	{
		FQualityMetrics()
		{
			AverageKbps.Resize(5);
			Reset();
		}
		void Reset()
		{
			AverageKbps.Reset();
			SelectedAtRatio = 0.0;
			SelectedAtTime = 0.0;
			DeselectedAtTime = 0.0;
			DeselectReason = EDeselectReason::None;
			LastEvaluationCount = 0;
			TickleCount = 0;
		}
		enum class EDeselectReason
		{
			None,
			Upswitch,
			Bandwidth,
			BufferLoss,
			DownloadError
		};

		TSimpleMovingAverage<double> AverageKbps;
		double SelectedAtRatio = 0.0;
		double SelectedAtTime = 0.0;
		double DeselectedAtTime = 0.0;
		EDeselectReason DeselectReason = EDeselectReason::None;
		uint32 LastEvaluationCount = 0;
		uint32 TickleCount = 0;
	};

	struct FStreamWorkVars
	{
		enum class EDecision
		{
			AllGood,
			NotConnectedAbort,				// Aborted because not connected to server in time.
			ConnectedAbort,					// Aborted for some reason while receiving data
			Rebuffered,						// Hit by rebuffering
		};

		struct FSegmentInfo
		{
			double BufferDurationAtStart = -1.0;
			double BufferDurationAtEnd = -1.0;
			double ExpectedNetworkLatency = -1.0;
			double SegmentDuration = 0.0;
			double DownloadTime = 0.0;
			double PlayPosAtDownloadEnd = -1.0;
			int32 Bitrate = 0;
			int32 QualityIndex = 0;
			bool bAborted = false;
		};

		FStreamWorkVars()
		{
			const int32 HistorySize = 3;
			AverageBandwidth.Resize(HistorySize);
			AverageThroughput.Resize(HistorySize);
			const int32 LatencyHistorySize = 5;
			AverageLatency.Resize(LatencyHistorySize);
			Reset();
		}

		void ClearForNextDownload()
		{
			BufferContentDurationAtSegmentStart = -1.0;
			ExpectedNetworkLatency = -1.0;
			QualityIndexDownloading = 0;
			BitrateDownloading = 0;
			Decision = EDecision::AllGood;
			bSufferedRebuffering = false;
			bRebufferingPenaltyApplied = false;
			bWentIntoOvertime = false;
			StreamReaderDecision.Reset();
		}
		void Reset()
		{
			ClearForNextDownload();
			AverageSegmentDuration.SetToInvalid();
			HighestQualityStreamBitrate = 0;
			LowestQualityStreamBitrate = 0;
			NumQualities = 0;
			NumConsecutiveSegmentErrors = 0;
			SegmentDownloadHistory.Clear();
			OverDownloadTimeTotal = 0.0;
			QualityMetrics.Empty();
			EvaluationCount = 0;
			NumSegmentsRebuffered = 0;
			// Note: Do not reset AverageBandwidth, AverageLatency and AverageThroughput!
		}

		void ApplyRebufferingPenalty(const TArray<TSharedPtrTS<FABRStreamInformation>>& InCandidates, int32 NumLevelsToDrop)
		{
			// This can be called from different threads!
			FScopeLock lock(&Lock);
			if (!bRebufferingPenaltyApplied)
			{
				bRebufferingPenaltyApplied = true;
				int32 DropQDownBitrate =  QualityIndexDownloading >= NumLevelsToDrop ? InCandidates[QualityIndexDownloading - NumLevelsToDrop]->Bitrate : BitrateDownloading;
				AverageThroughput.Reset();
				AverageBandwidth.Reset();
				int64 nv = Utils::Min(BitrateDownloading / 2, DropQDownBitrate);
				AverageThroughput.AddValue(nv);
				AverageBandwidth.AddValue(nv);
			}
		}

		mutable FCriticalSection Lock;

		TMap<int32, FQualityMetrics> QualityMetrics;
		TMediaQueueFixedStaticNoLock<FSegmentInfo, 20> SegmentDownloadHistory;
		TValueHistory<double> AverageLatency;
		TSimpleMovingAverage<int64> AverageBandwidth;
		TSimpleMovingAverage<int64> AverageThroughput;

		FTimeValue AverageSegmentDuration;
		int64 HighestQualityStreamBitrate = 0;
		int64 LowestQualityStreamBitrate = 0;
		int32 NumQualities = 0;
		int32 NumConsecutiveSegmentErrors = 0;

		double BufferContentDurationAtSegmentStart = -1.0;
		double ExpectedNetworkLatency = -1.0;
		double OverDownloadTimeTotal = 0.0;
		int32 QualityIndexDownloading = 0;
		int32 BitrateDownloading = 0;

		EDecision Decision = EDecision::AllGood;

		uint32 EvaluationCount = 0;
		uint32 NumSegmentsRebuffered = 0;

		bool bSufferedRebuffering = false;
		bool bRebufferingPenaltyApplied = false;
		bool bWentIntoOvertime = false;

		bool bBufferingWillCompleteOnTime = false;

		FABRDownloadProgressDecision StreamReaderDecision;
	};


	int32 GetQualityIndexForBitrate(EStreamType InStreamType, int32 InForBitrate)
	{
		const TArray<TSharedPtrTS<FABRStreamInformation>>& StreamInfos = Info->GetStreamInformations(InStreamType);
		const TSharedPtrTS<FABRStreamInformation>* Stream = StreamInfos.FindByPredicate([InForBitrate](const TSharedPtrTS<FABRStreamInformation>& InInfo) { return InForBitrate == InInfo->Bitrate;} );
		return Stream ? (*Stream)->QualityIndex : -1;
	}

	TSharedPtrTS<FABRStreamInformation> GetStreamInfoForQualityIndex(EStreamType InStreamType, int32 InQualityIndex)
	{
		const TArray<TSharedPtrTS<FABRStreamInformation>>& StreamInfos = Info->GetStreamInformations(InStreamType);
		const TSharedPtrTS<FABRStreamInformation>* Stream = StreamInfos.FindByPredicate([InQualityIndex](const TSharedPtrTS<FABRStreamInformation>& InInfo) { return InQualityIndex == InInfo->QualityIndex;} );
		return Stream ? (*Stream) : nullptr;
	}

	double GetPlayablePlayerDuration(double& OutBufferMax, bool& bEOS, EStreamType InStreamType)
	{
		IPlayerABRLiveControl::FABRBufferStats bs;
		Info->ABRGetStreamBufferStats(bs, InStreamType);
		bEOS = bs.bReachedEnd || bs.bEndOfTrack;
		OutBufferMax = bs.MaxBufferContentDuration.IsValid() ? bs.MaxBufferContentDuration.GetAsSeconds() : 1e10;
		return bs.PlayableContentDuration.GetAsSeconds();
	}

	bool HasStableBuffer(int32& OutGain, int32& OutTrend, EStreamType InStreamType);

	EStreamType GetPrimaryStreamType() const
	{
		return VideoWorkVars.HighestQualityStreamBitrate ? EStreamType::Video : EStreamType::Audio;
	}

	bool IsPrimaryStreamType(EStreamType InStreamType) const
	{
		return InStreamType == GetPrimaryStreamType();
	}

	FStreamWorkVars* GetWorkVars(EStreamType ForStreamType)
	{
		return ForStreamType == EStreamType::Video ? &VideoWorkVars : ForStreamType == EStreamType::Audio ? &AudioWorkVars : nullptr;
	}

	void ApplyRebufferingPenalty();

	void SetRenderRateScale(double InNewRate);

	bool IsVideoOnly() const
	{
		return AudioWorkVars.NumQualities == 0;
	}

	bool IsAudioOnly() const
	{
		return VideoWorkVars.NumQualities == 0;
	}

	IABRInfoInterface* Info;
	FCriticalSection Lock;

	FStreamWorkVars VideoWorkVars;
	FStreamWorkVars AudioWorkVars;

	int64 ForcedInitialBandwidth = 0;

	bool bIsBuffering = false;
	bool bIsRebuffering = false;
	bool bIsSeeking = false;
	bool bIsPaused = true;

	// Work variables used throughout the PrepareStreamCandidateList() -> EvaluateForError() -> EvaluateForQuality() -> PerformSelection() chain.
	bool bRetryIfPossible = false;
	bool bSkipWithFiller = false;

	// Configuration
	TMediaOptionalValue<int32> HTTPStatusCodeToDenyStream;
	const bool bEmergencyBufferSlowdownPossible = true;

	// Segment duration to use if no value can be obtained.
	const double DefaultAssumedSegmentDuration = 2.0;

	// Factor to scale the available bandwidth factor with. This can be used to be a bit conservative.
	const double UsableBandwidthScaleFactor = 0.85;

	const int32 NumQualityLevelDropsWhenAborting = 2;

	const double BufferingCompleteStableScaleBySegmentDuration = 0.6;
	const double EmitPartialDataIfBufferDurationBelow = 1.0;

	const double CheckBufferingAbortAfterSegDurationScale = 0.5;
	const double AbortBufferingIfLongerThanSegDurationScale = 1.8;

	const double LowBufferContentBackoff = 0.6;
	const double LowBufferMinMinPlayRate = 0.8;

	const double DefaultNetworkLatency = 0.4;
	const double SecondsToReconsiderDeselectedStreamAfter = 30.0;
	const uint32 NumTicklesToReconsiderDeselectedStreamAfter = 3;
	const double BandwidthScaleToReconsiderDeselectedStream = 1.5;
	const double ClampBandwidthToMaxStreamBitrateScaleFactor = 2.0;
	const double DownloadOvertimePenaltyScale = 0.5;

	const int32 StableBufferDramaticDropPercentage = -40;
	const double StableBufferNextHitBadDropSegmentDurationScale = 0.6;
	const double StableBufferByNetworkLatencyScale = 2.0;
	const double StableBufferBestBufferDurationByLatencyScale = 0.75;
	const double StableBufferConstantIncreaseBySegmentDuration = 0.75;
	const double StableBufferConstantDecreaseBySegmentDuration = 0.75;
	const double StableBufferRiskyLevelBySegmentDuration = 0.75;

#if ENABLE_CYCLE_CVAR
	bool bForceQualityCycling = false;
	int32 QualityCyclingIndex = 0;
	int32 QualityCyclingLimit = 0;
	bool bForceQualityLock = false;
	int32 QualityLockIndex = 0;
#endif
};



IABROnDemand* IABROnDemand::Create(IABRInfoInterface* InInfo, EMediaFormatType InFormatType, EABRPresentationType InPresentationType)
{
	return new FABROnDemand(InInfo, InFormatType, InPresentationType);
}






FABROnDemand::FABROnDemand(IABRInfoInterface* InInfo, EMediaFormatType InFormatType, EABRPresentationType InPresentationType)
	: Info(InInfo)
{
	if (Info->HaveOptionValue(ABR::OptionKeyABR_CDNSegmentDenyHTTPStatus))
	{
		HTTPStatusCodeToDenyStream.Set((int32) Info->GetOptionValue(ABR::OptionKeyABR_CDNSegmentDenyHTTPStatus).SafeGetInt64(-1));
	}

	bIsBuffering = false;
	bIsSeeking = false;
	bIsPaused = Info->ABRGetPlaySpeed() == FTimeValue::GetZero();
}

FABROnDemand::~FABROnDemand()
{
}

void FABROnDemand::ApplyRebufferingPenalty()
{
	const TArray<TSharedPtrTS<FABRStreamInformation>>& Candidates = Info->GetStreamInformations(GetPrimaryStreamType());
	FStreamWorkVars* WorkVars = GetWorkVars(GetPrimaryStreamType());
	if (WorkVars)
	{
		WorkVars->ApplyRebufferingPenalty(Candidates, NumQualityLevelDropsWhenAborting);
	}
}


FABRDownloadProgressDecision FABROnDemand::ReportDownloadProgress(const Metrics::FSegmentDownloadStats& SegmentDownloadStats)
{
	FStreamWorkVars* WorkVars = GetWorkVars(SegmentDownloadStats.StreamType);
	if (WorkVars)
	{
		uint32 Flags = WorkVars->StreamReaderDecision.Flags;

		if (SegmentDownloadStats.SegmentType == Metrics::ESegmentType::Media)
		{
			double BufferMaxDur;
			bool bEOS = false;
			const double playableSeconds = GetPlayablePlayerDuration(BufferMaxDur, bEOS, SegmentDownloadStats.StreamType);

			FScopeLock lock(&WorkVars->Lock);

			double EstimatedTotalDownloadTime = SegmentDownloadStats.Duration;

			const int32 QualityIndex = WorkVars->QualityIndexDownloading;
			const bool bIsEmittingPartial = (Flags & FABRDownloadProgressDecision::EDecisionFlags::eABR_EmitPartialData) != 0;

			// Estimate how long we will take to complete the download.
			// Base this off the byte sizes?
			if (SegmentDownloadStats.NumBytesDownloaded > 0 && SegmentDownloadStats.ByteSize > 0)
			{
				EstimatedTotalDownloadTime = (SegmentDownloadStats.TimeToDownload / SegmentDownloadStats.NumBytesDownloaded) * SegmentDownloadStats.ByteSize;
			}
			// Otherwise base it off the durations
			else if (SegmentDownloadStats.DurationDownloaded > 0.0 && SegmentDownloadStats.Duration > 0.0)
			{
				EstimatedTotalDownloadTime = (SegmentDownloadStats.TimeToDownload / SegmentDownloadStats.DurationDownloaded) * SegmentDownloadStats.Duration;
			}

			// If not already on the worst quality during playback, check if we should abort the download.
			if (!bIsBuffering && !bIsPaused && QualityIndex > 0)
			{
				if (SegmentDownloadStats.TimeToDownload > SegmentDownloadStats.Duration)
				{
					if (!bIsEmittingPartial)
					{
						// If we have not yet emitted the data loaded so far we abort when the total download time exceeds what is
						// currently available in the buffer plus what has been downloaded so far.
						if (EstimatedTotalDownloadTime > playableSeconds + SegmentDownloadStats.DurationDownloaded)
						{
							Flags = FABRDownloadProgressDecision::EDecisionFlags::eABR_AbortDownload;
							WorkVars->Decision = FStreamWorkVars::EDecision::ConnectedAbort;
						}
					}
					else
					{
						// Since we are already emitting partial segment data we check if an emergency slowdown is possible
						// and if so trigger it. Otherwise we abort if there is not enough content available.
						if (EstimatedTotalDownloadTime > playableSeconds)
						{
							if (bEmergencyBufferSlowdownPossible)
							{
								WorkVars->bWentIntoOvertime = true;
							}
							else
							{
								Flags = FABRDownloadProgressDecision::EDecisionFlags::eABR_AbortDownload;
								Flags |= FABRDownloadProgressDecision::EDecisionFlags::eABR_InsertFillerData;
								WorkVars->Decision = FStreamWorkVars::EDecision::ConnectedAbort;
							}
						}
					}
				}

				// If the buffer is low allow the data being streamed in to already be emitted to the buffer unless we are to abort.
				if (!bIsEmittingPartial && (Flags & FABRDownloadProgressDecision::EDecisionFlags::eABR_AbortDownload) == 0)
				{
					if (playableSeconds < EmitPartialDataIfBufferDurationBelow && SegmentDownloadStats.DurationDownloaded > 0.0 && SegmentDownloadStats.DurationDelivered == 0.0)
					{
						Flags |= FABRDownloadProgressDecision::EDecisionFlags::eABR_EmitPartialData;
					}
				}
			}
			// Otherwise, when buffering, check if this takes longer than we would like.
			else if (bIsBuffering && QualityIndex > 0 && !bIsEmittingPartial)
			{
				// Once the download time exceeds the segment duration * scale factor check if the estimated download time
				// to completion takes longer than the segment duration * another scale factor. If it does, abort.
				if (SegmentDownloadStats.TimeToDownload > SegmentDownloadStats.Duration * CheckBufferingAbortAfterSegDurationScale &&
					EstimatedTotalDownloadTime > SegmentDownloadStats.Duration * AbortBufferingIfLongerThanSegDurationScale)
				{
					Flags = FABRDownloadProgressDecision::EDecisionFlags::eABR_AbortDownload;
					WorkVars->Decision = FStreamWorkVars::EDecision::ConnectedAbort;
				}
			}

			// While buffering check when the segment is likely to complete downloading with enough buffered data
			// to allow playback from that point on.
			if (bIsBuffering && (Flags & (FABRDownloadProgressDecision::EDecisionFlags::eABR_AbortDownload | FABRDownloadProgressDecision::EDecisionFlags::eABR_EmitPartialData)) == 0)
			{
				const double EstimatedDownloadTimeRemaining = EstimatedTotalDownloadTime - SegmentDownloadStats.TimeToDownload;
				if (SegmentDownloadStats.DurationDownloaded / SegmentDownloadStats.Duration > BufferingCompleteStableScaleBySegmentDuration &&
					playableSeconds > EstimatedDownloadTimeRemaining)
				{
					WorkVars->bBufferingWillCompleteOnTime = true;
					// Since we assume to complete in time we will now allow the data to flow.
					Flags |= FABRDownloadProgressDecision::EDecisionFlags::eABR_EmitPartialData;
				}
			}

			// When aborting give a human readable reason.
			if ((Flags & FABRDownloadProgressDecision::EDecisionFlags::eABR_AbortDownload) != 0)
			{
				WorkVars->StreamReaderDecision.Reason = FString::Printf(TEXT("Abort download of %s segment @ %d bps for time %.3f with %.3fs in buffer and %.3fs of %.3fs fetched after %.3fs.")
					, GetStreamTypeName(SegmentDownloadStats.StreamType)
					, SegmentDownloadStats.Bitrate
					, SegmentDownloadStats.PresentationTime
					, playableSeconds
					, SegmentDownloadStats.DurationDownloaded
					, SegmentDownloadStats.Duration
					, SegmentDownloadStats.TimeToDownload);
			}
		}

		WorkVars->StreamReaderDecision.Flags = (FABRDownloadProgressDecision::EDecisionFlags) Flags;
		return WorkVars->StreamReaderDecision;
	}
	else
	{
		FABRDownloadProgressDecision Decision;
		Decision.Flags = FABRDownloadProgressDecision::EDecisionFlags::eABR_EmitPartialData;
		return Decision;
	}
}

void FABROnDemand::ReportDownloadEnd(const Metrics::FSegmentDownloadStats& SegmentDownloadStats)
{
	if (SegmentDownloadStats.bWasSkipped || SegmentDownloadStats.bWasFalloffSegment)
	{
		return;
	}

	FStreamWorkVars* WorkVars = GetWorkVars(SegmentDownloadStats.StreamType);
	if (WorkVars && SegmentDownloadStats.SegmentType == Metrics::ESegmentType::Media)
	{
		const int32 QualityIndex = GetQualityIndexForBitrate(SegmentDownloadStats.StreamType, SegmentDownloadStats.Bitrate);
		int64 Throughput = -1;

		FScopeLock lock(&WorkVars->Lock);
		if (!SegmentDownloadStats.bIsCachedResponse)
		{
			if (WorkVars->bSufferedRebuffering)
			{
				++WorkVars->NumSegmentsRebuffered;
				WorkVars->Decision = WorkVars->Decision == FStreamWorkVars::EDecision::AllGood ? FStreamWorkVars::EDecision::Rebuffered : WorkVars->Decision;
			}

			// Track average latency.
			if (SegmentDownloadStats.TimeToFirstByte > 0.0)
			{
				WorkVars->AverageLatency.AddValue(SegmentDownloadStats.TimeToFirstByte);
			}
			WorkVars->OverDownloadTimeTotal += SegmentDownloadStats.TimeToDownload - SegmentDownloadStats.DurationDelivered;

			// Calculate download bandwidth
			int64 Bandwidth = -1;
			if (SegmentDownloadStats.NumBytesDownloaded && SegmentDownloadStats.TimeToDownload > 0.0)
			{
				const double dt = SegmentDownloadStats.TimeToDownload - SegmentDownloadStats.TimeToFirstByte;
				const double DlBandwidth = dt > 0.0 ? SegmentDownloadStats.NumBytesDownloaded * 8 / (SegmentDownloadStats.TimeToDownload - SegmentDownloadStats.TimeToFirstByte) : 0.0;
				if (DlBandwidth > 0.0)
				{
					Bandwidth = Utils::Min((int64)DlBandwidth, (int64)(WorkVars->HighestQualityStreamBitrate * ClampBandwidthToMaxStreamBitrateScaleFactor));
				}
			}

			// Take a penalty if the download had to be aborted, otherwise add the bandwidth and throughput to the trackers.
			if (WorkVars->Decision == FStreamWorkVars::EDecision::NotConnectedAbort || WorkVars->Decision == FStreamWorkVars::EDecision::ConnectedAbort)
			{
				const TArray<TSharedPtrTS<FABRStreamInformation>>& Candidates = Info->GetStreamInformations(SegmentDownloadStats.StreamType);
				WorkVars->ApplyRebufferingPenalty(Candidates, NumQualityLevelDropsWhenAborting);
				Throughput = WorkVars->AverageThroughput.GetLastSample();
			}
			else
			{
				Throughput = Bandwidth;
				if (Throughput > 0)
				{
					WorkVars->AverageThroughput.AddValue(Throughput);
				}
				else
				{
					int64 HalfLast = WorkVars->AverageThroughput.GetLastSample() / 2;
					if (HalfLast > 0)
					{
						WorkVars->AverageThroughput.AddValue(HalfLast);
					}
				}
				if (Bandwidth > 0)
				{
					WorkVars->AverageBandwidth.AddValue(Bandwidth);
				}
			}
		}
		else
		{
			// When we hit the cache we cannot calculate a meaningful bandwidth. We need to update the averages nonetheless
			// to make a quality upswitch possible on one of the next uncached segments.
			Throughput = SegmentDownloadStats.Bitrate;
			const TArray<TSharedPtrTS<FABRStreamInformation>>& StreamInformation = Info->GetStreamInformations(SegmentDownloadStats.StreamType);
			const int64 LastAddedThroughput = WorkVars->AverageThroughput.GetLastSample();
			const int32 NextHighestQualityIndex = QualityIndex + 1 < StreamInformation.Num() ? QualityIndex + 1 : QualityIndex;
			const int32 NextHighestBitrate = StreamInformation[NextHighestQualityIndex]->Bitrate;
			// Last seen bandwidth already higher than what we might want to switch up to next?
			if (LastAddedThroughput > NextHighestBitrate)
			{
				// We want to bring the average down a bit in preparation for the next uncached segment in case the network
				// has degraded. This way we are not overshooting the target.
				Throughput = (LastAddedThroughput + NextHighestBitrate) / 2;
				WorkVars->AverageThroughput.AddValue(Throughput);
				WorkVars->AverageBandwidth.AddValue(Throughput);
			}
			else if (LastAddedThroughput > Throughput)
			{
				// The last bandwidth was somewhere between the bitrate of the cached segment and the next quality.
				// We would love to switch up with the next segment. This might be possible because we got this segment's data
				// at lightning speed and have its duration worth of time to spend on attempting the next segment download.
				// If that doesn't finish in time we can downswitch without hurting things too much.
				Throughput = NextHighestBitrate;
				WorkVars->AverageThroughput.InitializeTo(Throughput);
				WorkVars->AverageBandwidth.InitializeTo(Throughput);
			}
			else
			{
				// Let's try to bring the average up a bit.
				Throughput = (int32)(Throughput * 0.2 + NextHighestBitrate * 0.8);
				WorkVars->AverageThroughput.AddValue(Throughput);
				WorkVars->AverageBandwidth.AddValue(Throughput);
			}
		}

		if (Throughput > 0 && WorkVars->QualityMetrics.Contains(QualityIndex))
		{
			// Update the metrics of the downloaded segment
			FQualityMetrics& segQM = WorkVars->QualityMetrics[QualityIndex];
			segQM.AverageKbps.AddValue((double) Throughput / 1000.0);
		}

		FStreamWorkVars::FSegmentInfo si;
		double BufferMaxDur;
		bool bEOS = false;
		si.BufferDurationAtStart = WorkVars->BufferContentDurationAtSegmentStart;
		si.BufferDurationAtEnd = GetPlayablePlayerDuration(BufferMaxDur, bEOS, SegmentDownloadStats.StreamType);
		si.ExpectedNetworkLatency = WorkVars->ExpectedNetworkLatency;
		si.SegmentDuration = SegmentDownloadStats.Duration;
		si.DownloadTime = SegmentDownloadStats.TimeToDownload;
		si.PlayPosAtDownloadEnd = Info->ABRGetPlayPosition().GetAsSeconds();
		si.Bitrate = SegmentDownloadStats.Bitrate;
		si.QualityIndex = QualityIndex;
		si.bAborted = SegmentDownloadStats.bWasAborted;
		if (WorkVars->SegmentDownloadHistory.IsFull())
		{
			WorkVars->SegmentDownloadHistory.Pop();
		}
		WorkVars->SegmentDownloadHistory.Push(si);
		// After a media segment download we unlock the initial forced bitrate.
		if (SegmentDownloadStats.StreamType == GetPrimaryStreamType())
		{
			ForcedInitialBandwidth = 0;
		}
	}
}

void FABROnDemand::ReportBufferingStart(Metrics::EBufferingReason BufferingReason)
{
	bIsBuffering = true;
	bIsRebuffering = BufferingReason == Metrics::EBufferingReason::Rebuffering;
	bIsSeeking = BufferingReason == Metrics::EBufferingReason::Seeking;

	VideoWorkVars.bBufferingWillCompleteOnTime = false;
	AudioWorkVars.bBufferingWillCompleteOnTime = false;
	if (BufferingReason == Metrics::EBufferingReason::Rebuffering)
	{
		VideoWorkVars.bSufferedRebuffering = true;
		AudioWorkVars.bSufferedRebuffering = true;
	}
}

void FABROnDemand::ReportBufferingEnd(Metrics::EBufferingReason BufferingReason)
{
	bIsBuffering = false;
	bIsRebuffering = false;
	bIsSeeking = false;
}

void FABROnDemand::ReportPlaybackPaused()
{
	bIsPaused = true;
}

void FABROnDemand::ReportPlaybackResumed()
{
	bIsPaused = false;
}

void FABROnDemand::ReportPlaybackEnded()
{
	bIsBuffering = false;
	bIsSeeking = false;
	bIsPaused = true;
}

void FABROnDemand::RepresentationsChanged(EStreamType InStreamType, TSharedPtrTS<IManifest::IPlayPeriod> InCurrentPlayPeriod)
{
	FStreamWorkVars* WorkVars = GetWorkVars(InStreamType);
	if (WorkVars)
	{
		TArray<TSharedPtrTS<FABRStreamInformation>> Representations = Info->GetStreamInformations(InStreamType);

		FScopeLock lock(&WorkVars->Lock);
		WorkVars->Reset();
		WorkVars->AverageSegmentDuration.SetToInvalid();
		WorkVars->HighestQualityStreamBitrate = 0;
		WorkVars->LowestQualityStreamBitrate = 1000000000;
		WorkVars->NumQualities = Representations.Num();
		if (Representations.Num())
		{
			InCurrentPlayPeriod->GetAverageSegmentDuration(WorkVars->AverageSegmentDuration, Representations[0]->AdaptationSetUniqueID, Representations[0]->RepresentationUniqueID);
			for(auto &Rep : Representations)
			{
				if (Rep->Bitrate > WorkVars->HighestQualityStreamBitrate)
				{
					WorkVars->HighestQualityStreamBitrate = Rep->Bitrate;
				}
				if (Rep->Bitrate < WorkVars->LowestQualityStreamBitrate)
				{
					WorkVars->LowestQualityStreamBitrate = Rep->Bitrate;
				}
			}
		}
	}
}

void FABROnDemand::SetBandwidth(int64 InBitsPerSecond)
{
	ForcedInitialBandwidth = Utils::Max((int64)0, InBitsPerSecond);
}

void FABROnDemand::SetForcedNextBandwidth(int64 InBitsPerSecond, double /*minBufferTimeBeforePlayback*/)
{
	ForcedInitialBandwidth = Utils::Max((int64)0, InBitsPerSecond);
}

int64 FABROnDemand::GetLastBandwidth()
{
	FStreamWorkVars* WorkVars = GetWorkVars(GetPrimaryStreamType());
	return WorkVars ? WorkVars->AverageBandwidth.GetLastSample() : ForcedInitialBandwidth;
}

int64 FABROnDemand::GetAverageBandwidth()
{
	FStreamWorkVars* WorkVars = GetWorkVars(GetPrimaryStreamType());
	return WorkVars ? WorkVars->AverageBandwidth.GetSMA(ForcedInitialBandwidth) : ForcedInitialBandwidth;
}

int64 FABROnDemand::GetAverageThroughput()
{
	FStreamWorkVars* WorkVars = GetWorkVars(GetPrimaryStreamType());
	return WorkVars ? WorkVars->AverageThroughput.GetSMA(ForcedInitialBandwidth) : ForcedInitialBandwidth;
}

double FABROnDemand::GetAverageLatency()
{
	FStreamWorkVars* WorkVars = GetWorkVars(GetPrimaryStreamType());
	return WorkVars ? WorkVars->AverageLatency.GetWeightedMax() : 0.0;
}


void FABROnDemand::PrepareStreamCandidateList(TArray<TSharedPtrTS<FABRStreamInformation>>& OutCandidates, EStreamType StreamType, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const FTimeValue& TimeNow)
{
	bRetryIfPossible = false;
	bSkipWithFiller = false;

	// Get the list of streams for this type.
	OutCandidates = Info->GetStreamInformations(StreamType);
}

IAdaptiveStreamSelector::ESegmentAction FABROnDemand::EvaluateForError(TArray<TSharedPtrTS<FABRStreamInformation>>& InOutCandidates, EStreamType StreamType, FTimeValue& OutDelay, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const TSharedPtrTS<const IStreamSegment>& CurrentSegment, const FTimeValue& TimeNow)
{
	FStreamWorkVars* WorkVars = GetWorkVars(StreamType);
	if (!WorkVars)
	{
		return IAdaptiveStreamSelector::ESegmentAction::Fail;
	}
	if (CurrentSegment.IsValid())
	{
		Metrics::FSegmentDownloadStats Stats;
		CurrentSegment->GetDownloadStats(Stats);
		// Try to get the stream information for the current downloaded segment. We may not find it on a period transition where the
		// segment is the last of the previous period.
		TSharedPtrTS<FABRStreamInformation> CurrentStreamInfo = Info->GetStreamInformation(Stats);
		if (CurrentStreamInfo.IsValid())
		{
			// Remember stats
			CurrentStreamInfo->Health.LastDownloadStats = Stats;

			if (!Stats.bWasSuccessful)
			{
				if (Stats.bWaitingForRemoteRetryElement)
				{
					return IAdaptiveStreamSelector::ESegmentAction::Retry;
				}

				// If this is the first failure for this segment (not being retried yet) increase
				// the number of consecutively failed segments.
				if (Stats.RetryNumber == 0)
				{
					++WorkVars->NumConsecutiveSegmentErrors;
				}

				// Too many failures already? It's unlikely that there is a way that would magically fix itself now.
				if (Stats.RetryNumber >= 3)
				{
					Info->LogMessage(IInfoLog::ELevel::Error, FString::Printf(TEXT("Exceeded permissable number of retries (%d). Failing now."), Stats.RetryNumber));
					return IAdaptiveStreamSelector::ESegmentAction::Fail;
				}
				if (WorkVars->NumConsecutiveSegmentErrors >= 5)
				{
					Info->LogMessage(IInfoLog::ELevel::Error, FString::Printf(TEXT("Exceeded permissable number of consecutive segment failures (%d). Failing now."), WorkVars->NumConsecutiveSegmentErrors));
					return IAdaptiveStreamSelector::ESegmentAction::Fail;
				}

				// Is this an init segment?
				if (Stats.SegmentType == Metrics::ESegmentType::Init)
				{
					bRetryIfPossible = true;
					// A failure other than having aborted in ReportDownloadProgress() ?
					if (!Stats.bWasAborted)
					{
						// Did the init segment fail to be parsed or does the HTTP status match the one used to disable the stream?
						// If so this stream is dead for good.
						if (Stats.bParseFailure || (HTTPStatusCodeToDenyStream.IsSet() && HTTPStatusCodeToDenyStream.Value() == Stats.HTTPStatusCode))
						{
							CurrentStreamInfo->Health.BecomesAvailableAgainAtUTC.SetToInvalid();
						}
						else if (Stats.HTTPStatusCode && Stats.RetryNumber == 0)
						{
							// Do one more try.
							OutDelay.SetFromMilliseconds(150);
						}
						// Take this stream offline for a brief moment.
						else if (CurrentStreamInfo->Health.BecomesAvailableAgainAtUTC == FTimeValue::GetZero())
						{
							CurrentStreamInfo->Health.BecomesAvailableAgainAtUTC = TimeNow + FTimeValue().SetFromMilliseconds(1000);
						}
					}
				}
				// A media segment failure
				else
				{
					int64 RetryDelay = 0;
					// Check if there is a HTTP status code set which, if returned, is used to disable this stream permanently.
					if (HTTPStatusCodeToDenyStream.IsSet() && HTTPStatusCodeToDenyStream.Value() == Stats.HTTPStatusCode)
					{
						CurrentStreamInfo->Health.BecomesAvailableAgainAtUTC.SetToInvalid();
						bRetryIfPossible = true;
						bSkipWithFiller = false;
					}
					else
					{
						bRetryIfPossible = true;
						bSkipWithFiller = true;

						// Did we abort that stream in ReportDownloadProgress() ?
						if (!Stats.bWasAborted)
						{
							// Take a stream offline for a brief moment unless it is the worst one.
							if (IsPrimaryStreamType(Stats.StreamType))
							{
								if (CurrentStreamInfo->QualityIndex != 0)
								{
									if (CurrentStreamInfo->Health.BecomesAvailableAgainAtUTC == FTimeValue::GetZero())
									{
										CurrentStreamInfo->Health.BecomesAvailableAgainAtUTC = TimeNow + FTimeValue().SetFromMilliseconds(1000);
									}
								}
								else if (Stats.RetryNumber < 2)
								{
									RetryDelay = 150;
								}
								else
								{
									bRetryIfPossible = false;
								}
							}
							else
							{
								if (Stats.RetryNumber == 0)
								{
									RetryDelay = 150;
								}
								else
								{
									bRetryIfPossible = false;
								}
							}
						}

						// If any content has already been put out into the buffers we cannot retry the segment on another quality level.
						if (Stats.DurationDelivered > 0.0)
						{
							bRetryIfPossible = false;
							bSkipWithFiller = false;
						}
						else if (RetryDelay > 0)
						{
							OutDelay.SetFromMilliseconds(RetryDelay);
						}
					}
				}
			}
			else
			{
				if (!Stats.bInsertedFillerData)
				{
					WorkVars->NumConsecutiveSegmentErrors = 0;
				}
			}
		}
	}
	return IAdaptiveStreamSelector::ESegmentAction::FetchNext;
}


IAdaptiveStreamSelector::ESegmentAction FABROnDemand::EvaluateForQuality(TArray<TSharedPtrTS<FABRStreamInformation>>& InOutCandidates, EStreamType StreamType, FTimeValue& OutDelay, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const TSharedPtrTS<const IStreamSegment>& CurrentSegment, const FTimeValue& TimeNow)
{
	/*
		This method doesn't evaluate which exact stream to use. It merely reduces the candidates based on externally
		set limits, like maximum bitrate and resolution.
		The calling ABR will further reduce this list by removing streams that are not healthy.
	*/
	if (InOutCandidates.Num())
	{
		if (StreamType == EStreamType::Video)
		{
			TArray<TSharedPtrTS<FABRStreamInformation>> PossibleRepresentations;
			PossibleRepresentations.Add(InOutCandidates[0]);
			const int32 MaxAllowedBandwidth = Info->GetBandwidthCeiling();
			const FIntPoint MaxAllowedResolution = Info->GetMaxStreamResolution();
			for(int32 nStr=1; nStr<InOutCandidates.Num(); ++nStr)
			{
				// Check if bitrate and resolution are acceptable
				if (InOutCandidates[nStr]->Bitrate <= MaxAllowedBandwidth && !InOutCandidates[nStr]->ExceedsLimit(MaxAllowedResolution))
				{
					PossibleRepresentations.Add(InOutCandidates[nStr]);
				}
			}
			Swap(InOutCandidates, PossibleRepresentations);
		}
		else if (StreamType == EStreamType::Audio)
		{
			if (IsAudioOnly())
			{
				TArray<TSharedPtrTS<FABRStreamInformation>> PossibleRepresentations;
				PossibleRepresentations.Add(InOutCandidates[0]);
				const int32 MaxAllowedBandwidth = Info->GetBandwidthCeiling();
				for(int32 nStr=1; nStr<InOutCandidates.Num(); ++nStr)
				{
					// Check if bitrate is acceptable
					if (InOutCandidates[nStr]->Bitrate <= MaxAllowedBandwidth)
					{
						PossibleRepresentations.Add(InOutCandidates[nStr]);
					}
				}
				Swap(InOutCandidates, PossibleRepresentations);
			}
			else
			{
				InOutCandidates = Info->GetStreamInformations(StreamType);
			}
		}
	}
	return IAdaptiveStreamSelector::ESegmentAction::FetchNext;
}


IAdaptiveStreamSelector::ESegmentAction FABROnDemand::PerformSelection(const TArray<TSharedPtrTS<FABRStreamInformation>>& InCandidates, EStreamType StreamType, FTimeValue& OutDelay, const TSharedPtrTS<IManifest::IPlayPeriod>& CurrentPlayPeriod, const TSharedPtrTS<const IStreamSegment>& CurrentSegment, const FTimeValue& TimeNow)
{
	if (InCandidates.Num())
	{
		FStreamWorkVars* WorkVars = GetWorkVars(StreamType);
		if (!WorkVars)
		{
			return IAdaptiveStreamSelector::ESegmentAction::Fail;
		}
		double Now = Info->ABRGetWallclockTime().GetAsSeconds();

		double BandwidthScore = 1.0;
		int32 NewQualityIndex = -1;

		int32 CurrentStreamQualityIndex = -1;

		int32 BufferTrend = 0;
		int32 BufferGain = 0;
		bool bIsBufferStable = true;

		/*
			When playing slower than normal we don't want to affect bandwidth scoring such that it would
			allow to switch up in quality. Playing slower means that we need to back off because we are
			not getting new data fast enough, so switching up would be quite detrimental.
		*/
		double ConsumptionRateScale = Info->ABRGetRenderRateScale();
		if (ConsumptionRateScale < 1.0)
		{
			ConsumptionRateScale = 1.0;
		}

		double BufferMaxDur;
		bool bEOS = false;
		const double AvailableDuration = GetPlayablePlayerDuration(BufferMaxDur, bEOS, StreamType);
		const double DownloadLatency = WorkVars->AverageLatency.GetWeightedMax(DefaultNetworkLatency);

		FScopeLock lock(&WorkVars->Lock);
		if (IsPrimaryStreamType(StreamType))
		{
			int64 AvailableDownloadBPS = 0;
			const int64 DefaultInitialBandwidth = Utils::Max(WorkVars->LowestQualityStreamBitrate, ForcedInitialBandwidth);
			AvailableDownloadBPS = Utils::Min(WorkVars->AverageBandwidth.GetWMA(DefaultInitialBandwidth), WorkVars->AverageThroughput.GetWMA(DefaultInitialBandwidth));
			AvailableDownloadBPS *= UsableBandwidthScaleFactor;

			++WorkVars->EvaluationCount;

			TArray<FDecisionAttributes> QualityDecision;

			bIsBufferStable = HasStableBuffer(BufferGain, BufferTrend, StreamType);
			CurrentStreamQualityIndex = WorkVars->SegmentDownloadHistory.Num() ? WorkVars->SegmentDownloadHistory.BackRef().QualityIndex : -1;

			double OvertimePenalty = WorkVars->OverDownloadTimeTotal > 0.0 ? WorkVars->OverDownloadTimeTotal * DownloadOvertimePenaltyScale : 0.0;
			WorkVars->OverDownloadTimeTotal = 0.0;

			const double AvgSegDur = WorkVars->AverageSegmentDuration.GetAsSeconds(DefaultAssumedSegmentDuration);
			for(auto &Can : InCandidates)
			{
				int64 EstimatedSegmentBitSize = Can->Bitrate * AvgSegDur;
				FDecisionAttributes da;
				da.QualityIndex = Can->QualityIndex;
				da.Bitrate = Can->Bitrate;
				da.EstimatedTimeToDownload = AvailableDownloadBPS > 0.0 ? DownloadLatency + OvertimePenalty + EstimatedSegmentBitSize / (double)AvailableDownloadBPS : AvgSegDur;
				da.BandwidthScore = AvgSegDur / (da.EstimatedTimeToDownload * ConsumptionRateScale);
				// If there is an enforced bitrate for the first x seconds then force the stream feasible.
				if (ForcedInitialBandwidth && Can->Bitrate <= ForcedInitialBandwidth)
				{
					da.BandwidthScore = 1.0;
				}
				QualityDecision.Emplace(MoveTemp(da));
			}

			// First segment?
			if (CurrentStreamQualityIndex < 0)
			{
				for(int32 i=QualityDecision.Num()-1; i>=0; --i)
				{
					if (QualityDecision[i].BandwidthScore >= 1.0 || i==0)
					{
						QualityDecision[i].bIsCandidate = true;
						BandwidthScore = QualityDecision[i].BandwidthScore;
						NewQualityIndex = QualityDecision[i].QualityIndex;
						break;
					}
				}
			}
			else
			{
				// Use different bandwidth scale ratios to perform up-/down switching based on buffer trend.
				double UpswitchRatio = 1.2;
				double DownswitchRatio = 1.0;
				int32 MaxQualityUpswitchLevels = 2;
				check(BufferTrend >= -2 && BufferTrend <= 2);
				if (BufferTrend >= -2 && BufferTrend <= 2)
				{
					if (bIsBufferStable)
					{
						const double UpRatios[] = { 100.0, 10.0, 1.3, 1.1, 1.05 };
						const double DownRatios[] = { 1.0, 1.0, 1.0, 0.95, 0.9 };
						const int32 MaxUpLevels[] = { 0, 0, 1, 1, 2 };

						UpswitchRatio = UpRatios[ BufferTrend + 2 ];
						DownswitchRatio = DownRatios[ BufferTrend + 2 ];
						MaxQualityUpswitchLevels = MaxUpLevels[ BufferTrend + 2 ];
					}
					else
					{
						const double UpRatios[] = { 100.0, 10.0, 1.2, 1.2, 1.2 };
						const double DownRatios[] = { 1.1, 1.0, 1.0, 1.0, 1.0 };
						const int32 MaxUpLevels[] = { 0, 0, 1, 1, 1 };

						UpswitchRatio = UpRatios[ BufferTrend + 2 ];
						DownswitchRatio = DownRatios[ BufferTrend + 2 ];
						MaxQualityUpswitchLevels = MaxUpLevels[ BufferTrend + 2 ];
					}
				}

				for(auto &qd : QualityDecision)
				{
					if (qd.QualityIndex > CurrentStreamQualityIndex && qd.BandwidthScore >= UpswitchRatio)
					{
						bool bIsUsable = true;
						if (WorkVars->QualityMetrics.Contains(qd.QualityIndex))
						{
							FQualityMetrics& candQM = WorkVars->QualityMetrics[qd.QualityIndex];
							if (candQM.DeselectReason == FQualityMetrics::EDeselectReason::BufferLoss)
							{
								bIsUsable = false;
								uint32 PrevEvalCount = candQM.LastEvaluationCount;
								candQM.LastEvaluationCount = WorkVars->EvaluationCount;
								if (candQM.LastEvaluationCount - PrevEvalCount == 1)
								{
									++candQM.TickleCount;
								}
								else
								{
									candQM.TickleCount = 0;
								}

								const double TimeSinceLoss = Now - candQM.DeselectedAtTime;
								/*
									After some time or number of consecutive times (tickles) this quality is deemed usable
									we add the stream's bandwidth to the average it was playing at to gradually
									lower the limit at which to consider this stream again.
								*/
								if (TimeSinceLoss > SecondsToReconsiderDeselectedStreamAfter || candQM.TickleCount >= NumTicklesToReconsiderDeselectedStreamAfter)
								{
									candQM.AverageKbps.AddValue(qd.Bitrate / 1000);
								}
								int64 PlayedAt = candQM.AverageKbps.GetAverage();
								if (AvailableDownloadBPS/1000.0 > PlayedAt * BandwidthScaleToReconsiderDeselectedStream)
								{
									bIsUsable = true;
								}
							}
						}

						// If the quality upswitch exceeds the number of steps we are allowed to switch up, then we do not use this stream.
						if (qd.QualityIndex - CurrentStreamQualityIndex > MaxQualityUpswitchLevels)
						{
							bIsUsable = false;
						}

						qd.bIsCandidate = bIsUsable;
					}
					if (qd.QualityIndex <= CurrentStreamQualityIndex && qd.BandwidthScore >= DownswitchRatio)
					{
						qd.bIsCandidate = true;
					}
				}
			}

			for(int32 i=QualityDecision.Num()-1; i>=0; --i)
			{
				// If the current stream had a download issue do not use it or any better one again in this iteration.
				if (QualityDecision[i].QualityIndex >= CurrentStreamQualityIndex &&
					(WorkVars->Decision == FStreamWorkVars::EDecision::NotConnectedAbort ||
					 WorkVars->Decision == FStreamWorkVars::EDecision::ConnectedAbort ||
					 WorkVars->Decision == FStreamWorkVars::EDecision::Rebuffered))
				{
					QualityDecision[i].bIsCandidate = false;
				}

				if (QualityDecision[i].bIsCandidate || i==0)
				{
					BandwidthScore = QualityDecision[i].BandwidthScore;
					NewQualityIndex = QualityDecision[i].QualityIndex;
					break;
				}
			}

#if ENABLE_CYCLE_CVAR
			if (bForceQualityCycling)
			{
				if (QualityCyclingIndex >= Utils::Min(InCandidates.Num(), QualityCyclingLimit))
				{
					QualityCyclingIndex = 0;
				}
				NewQualityIndex = InCandidates[QualityCyclingIndex++]->QualityIndex;
				TSharedPtrTS<FABRStreamInformation> Cnd = GetStreamInfoForQualityIndex(StreamType, NewQualityIndex);
				if (Cnd.IsValid())
				{
					Info->LogMessage(IInfoLog::ELevel::Info, FString::Printf(TEXT("Cycling to quality index %d (%d*%d @ %d bps)"), NewQualityIndex, Cnd->Resolution.X, Cnd->Resolution.Y, Cnd->Bitrate));
				}
			}
			if (bForceQualityLock)
			{
				NewQualityIndex = Utils::Min(InCandidates.Num(), QualityLockIndex) - 1;
				TSharedPtrTS<FABRStreamInformation> Cnd = GetStreamInfoForQualityIndex(StreamType, NewQualityIndex);
				if (Cnd.IsValid())
				{
					Info->LogMessage(IInfoLog::ELevel::Info, FString::Printf(TEXT("Forcing quality index %d (%d*%d @ %d bps)"), NewQualityIndex, Cnd->Resolution.X, Cnd->Resolution.Y, Cnd->Bitrate));
				}
			}
#endif
		}
		else
		{
			TArray<FDecisionAttributes> QualityDecision;

			CurrentStreamQualityIndex = WorkVars->SegmentDownloadHistory.Num() ? WorkVars->SegmentDownloadHistory.BackRef().QualityIndex : -1;

			for(auto &Can : InCandidates)
			{
				FDecisionAttributes da;
				da.QualityIndex = Can->QualityIndex;
				da.Bitrate = Can->Bitrate;
				da.bIsCandidate = true;
				QualityDecision.Emplace(MoveTemp(da));
			}

			for(int32 i=QualityDecision.Num()-1; i>=0; --i)
			{
				if (QualityDecision[i].bIsCandidate || i==0)
				{
					BandwidthScore = QualityDecision[i].BandwidthScore;
					NewQualityIndex = QualityDecision[i].QualityIndex;
					break;
				}
			}
		}

		TSharedPtrTS<FABRStreamInformation> Candidate = GetStreamInfoForQualityIndex(StreamType, NewQualityIndex);
		if (Candidate.IsValid())
		{
			if (NewQualityIndex != CurrentStreamQualityIndex)
			{
				FQualityMetrics& newQM = WorkVars->QualityMetrics.FindOrAdd(NewQualityIndex);
				newQM.AverageKbps.Reset();
				newQM.SelectedAtRatio = BandwidthScore;
				newQM.SelectedAtTime = Now;
				newQM.DeselectedAtTime = Now;
				newQM.DeselectReason = FQualityMetrics::EDeselectReason::None;

				if (CurrentStreamQualityIndex >= 0)
				{
					FQualityMetrics& leaveQM = WorkVars->QualityMetrics.FindOrAdd(CurrentStreamQualityIndex);
					leaveQM.DeselectedAtTime = Now;

					FQualityMetrics::EDeselectReason SwitchReason = FQualityMetrics::EDeselectReason::None;
					if (NewQualityIndex < CurrentStreamQualityIndex)
					{
						if (WorkVars->Decision == FStreamWorkVars::EDecision::AllGood)
						{
							if (!bIsBufferStable && BufferTrend < 0)
							{
								SwitchReason = FQualityMetrics::EDeselectReason::BufferLoss;
							}
							else
							{
								SwitchReason = FQualityMetrics::EDeselectReason::Bandwidth;
							}
						}
						else
						{
							SwitchReason = FQualityMetrics::EDeselectReason::DownloadError;
						}
					}
					else
					{
						/*
							When switching up we need to change all the lower quality stream deselect reason
							from "buffer loss" to "bandwidth" to allow them to be selected again in the next downswitch.
						*/
						for(auto &qm : WorkVars->QualityMetrics)
						{
							if (qm.Key < NewQualityIndex)
							{
								qm.Value.DeselectReason = qm.Value.DeselectReason == FQualityMetrics::EDeselectReason::BufferLoss ? FQualityMetrics::EDeselectReason::Bandwidth : qm.Value.DeselectReason;
							}
						}
						SwitchReason = FQualityMetrics::EDeselectReason::Upswitch;
					}
					leaveQM.DeselectReason = SwitchReason;
				}
			}

			WorkVars->ClearForNextDownload();
			WorkVars->QualityIndexDownloading = NewQualityIndex;
			WorkVars->BitrateDownloading = Candidate->Bitrate;
			WorkVars->BufferContentDurationAtSegmentStart = AvailableDuration;
			WorkVars->ExpectedNetworkLatency = DownloadLatency;
			lock.Unlock();

			CurrentPlayPeriod->SelectStream(Candidate->AdaptationSetUniqueID, Candidate->RepresentationUniqueID, Candidate->QualityIndex, Info->GetStreamInformations(StreamType).Num()-1);
			if (bRetryIfPossible)
			{
				return IAdaptiveStreamSelector::ESegmentAction::Retry;
			}
			else if (bSkipWithFiller)
			{
				return IAdaptiveStreamSelector::ESegmentAction::Fill;
			}
			else
			{
				return IAdaptiveStreamSelector::ESegmentAction::FetchNext;
			}
		}
	}
	else
	{
		// Note: Are there representations we could lift the temporary denylist from?
		if (bSkipWithFiller)
		{
			return IAdaptiveStreamSelector::ESegmentAction::Fill;
		}
	}
	return IAdaptiveStreamSelector::ESegmentAction::Fail;
}



bool FABROnDemand::HasStableBuffer(int32& OutGain, int32& OutTrend, EStreamType InStreamType)
{
	OutTrend = 0;
	OutGain = 0;

	const FStreamWorkVars* WorkVars = GetWorkVars(InStreamType);
	if (!WorkVars)
	{
		return true;
	}
	FScopeLock lock(&WorkVars->Lock);
	// With insufficient download history we always treat the buffer as unstable.
	if (WorkVars->SegmentDownloadHistory.Num() <= 1)
	{
		return false;
	}

	bool bEOS = false;
	double BufferMaxDur;
	const double AvailableDuration = GetPlayablePlayerDuration(BufferMaxDur, bEOS, InStreamType);
	const double SegmentDuration = WorkVars->AverageSegmentDuration.GetAsSeconds(DefaultAssumedSegmentDuration);

	// Try to determine if the buffer is stable.
	const FStreamWorkVars::FSegmentInfo& Last = WorkVars->SegmentDownloadHistory.BackRef();
	const double NetworkLatency = WorkVars->AverageLatency.GetSMA();

	// No data at all?
	if (Last.BufferDurationAtEnd == 0.0 || Last.BufferDurationAtStart == 0.0)
	{
		return false;
	}


	// Buffer level
	double r = Last.BufferDurationAtEnd / Last.BufferDurationAtStart;
	OutGain = (int32)(r >= 1.0 ? (r - 1.0) * 100.0 : (1.0 - r) * -100.0);
	// If we just took a large buffer loss we say the buffer is not stable, regardless of how much content is in there.
	if (OutGain < StableBufferDramaticDropPercentage)
	{
		OutTrend = -2;
		return false;
	}

	// If we took a hit and the same hit again would put us under a given segment duration's worth then we are not stable.
	if (OutGain < 0 && Last.BufferDurationAtEnd * r < SegmentDuration * StableBufferNextHitBadDropSegmentDurationScale)
	{
		OutTrend = -2;
		return false;
	}

	// Because of constant jitter we cannot really expect to get more data buffered than that
	const double BestExpectedBufferedDuration = BufferMaxDur * StableBufferBestBufferDurationByLatencyScale;

	// If we have what we can expect then we are stable.
	if (AvailableDuration >= BestExpectedBufferedDuration)
	{
		OutTrend = 2;
		return true;
	}

	// Do we currently have more than the network latency?
	const bool bMoreThanNetworkLatency = AvailableDuration >= NetworkLatency * StableBufferByNetworkLatencyScale;
	const bool bConsiderStable = bMoreThanNetworkLatency;

	// We need to look at the past buffer ratios to see how they behave.
	const int32 kLastN = 3;
	const int32 kLastI = WorkVars->SegmentDownloadHistory.Num();
	const int32 NumRecents = Utils::Min(kLastN, kLastI);
	int32 SignChanges = 0;
	double PrevChange = 0.0;
	TValueHistory<double> AvgBuffDiffs;
	AvgBuffDiffs.Resize(NumRecents - 1);
	for(int32 i=kLastI-NumRecents; i<kLastI-1; ++i)
	{
		double dx = WorkVars->SegmentDownloadHistory[i+1].BufferDurationAtEnd - WorkVars->SegmentDownloadHistory[i].BufferDurationAtEnd;
		AvgBuffDiffs.AddValue(dx);
		PrevChange = i==kLastI-NumRecents ? dx : PrevChange;
		SignChanges += PrevChange * dx < 0.0 ? 1 : 0;
		PrevChange = dx;
	}
	const double tdiff = Last.BufferDurationAtEnd - WorkVars->SegmentDownloadHistory[kLastI-NumRecents].BufferDurationAtEnd;
	// No sign changes? (constant increase or decrease)
	if (SignChanges == 0 && tdiff > 0.0)
	{
		if (AvailableDuration > SegmentDuration * StableBufferConstantIncreaseBySegmentDuration)
		{
			OutTrend = 1;
			return bConsiderStable;
		}
	}
	if (SignChanges == 0 && -tdiff > SegmentDuration * StableBufferConstantDecreaseBySegmentDuration)
	{
		OutTrend = -1;
		return false;
	}

	// Alternating gain and loss. Is the average change positive (gaining)?
	const double avgChange = AvgBuffDiffs.GetWMA(tdiff);
	if (avgChange > 0.0 && AvailableDuration > SegmentDuration)
	{
		OutTrend = 1;
		return bConsiderStable;
	}

	// Assume no trend
	OutTrend = 0;
	// If average change is negative, or the total difference between the first and last inspected history
	// samples is a loss, or the most recent gain is a loss set the trend to be declining.
	if (avgChange < 0.0 || tdiff < 0.0 || OutGain < 0)
	{
		OutTrend = -1;
	}
	// If still enough content available we say that we are still stable at the moment.
	if (AvailableDuration > SegmentDuration * StableBufferRiskyLevelBySegmentDuration)
	{
		return bConsiderStable;
	}
	return false;
}


void FABROnDemand::GetSwitchParams(FABRSwitchParams& OutSwitchParams)
{
	OutSwitchParams = {};
	OutSwitchParams.UsableBandwidthScaleFactor = UsableBandwidthScaleFactor;
	OutSwitchParams.MinimumUpswitchScaleFactor = 1.5;
}

FTimeValue FABROnDemand::GetMinBufferTimeForPlayback(IAdaptiveStreamSelector::EMinBufferType InBufferingType, FTimeValue InDefaultMBT)
{
	const FStreamWorkVars* WorkVars = GetWorkVars(GetPrimaryStreamType());
	// When it has been determined that buffering will soon be done return a value small enough to just start now.
	if (WorkVars && WorkVars->bBufferingWillCompleteOnTime)
	{
		return FTimeValue(0.1);
	}
	return FTimeValue();
}

IAdaptiveStreamSelector::FRebufferAction FABROnDemand::GetRebufferAction()
{
	IAdaptiveStreamSelector::FRebufferAction Action;
	Action.Action = IAdaptiveStreamSelector::FRebufferAction::EAction::Restart;
	ApplyRebufferingPenalty();
	return Action;
}


IAdaptiveStreamSelector::EHandlingAction FABROnDemand::PeriodicHandle()
{
	IAdaptiveStreamSelector::EHandlingAction NextAction = IAdaptiveStreamSelector::EHandlingAction::None;

	// Perform catch up / slow down of playback when playing (not paused and not buffering).
	if (!bIsPaused && !bIsBuffering && Info->ABRGetPlaySpeed() != FTimeValue::GetZero())
	{
		const EStreamType StreamType = GetPrimaryStreamType();
		const FStreamWorkVars* WorkVars = GetWorkVars(StreamType);
		if (WorkVars)
		{
			bool bEOS = false;
			double BufferMaxDur;
			const double AvailableBufferedDuration = GetPlayablePlayerDuration(BufferMaxDur, bEOS, StreamType);
			const double NetworkLatency = WorkVars->AverageLatency.GetWeightedMax(DefaultNetworkLatency);
			const double CurrentPlayRate = Info->ABRGetRenderRateScale();
			const bool bOvertime = WorkVars->bWentIntoOvertime;

			// Slow down because of insufficient buffered data?
			bool bBufferSlowDown = bOvertime || (!bEOS && AvailableBufferedDuration < Utils::Max(LowBufferContentBackoff, NetworkLatency));
			if (bBufferSlowDown)
			{
				const double NewRate = LowBufferMinMinPlayRate;
				SetRenderRateScale(NewRate);
			}
			else if (CurrentPlayRate != 1.0)
			{
				SetRenderRateScale(1.0);
			}
		}
	}
#if ENABLE_CYCLE_CVAR
	int32 CycleQuality = CVarElectraABRVODCycle.GetValueOnAnyThread();
	if (CycleQuality && CycleQuality!=QualityCyclingLimit)
	{
		QualityCyclingIndex = bForceQualityCycling ? QualityCyclingIndex : 0;
		QualityCyclingLimit = CycleQuality;
		bForceQualityCycling = true;
		Info->LogMessage(IInfoLog::ELevel::Info, FString::Printf(TEXT("Enabling quality cycling up to quality %d"), CycleQuality));
	}
	else if (CycleQuality == 0 && bForceQualityCycling)
	{
		bForceQualityCycling = false;
		QualityCyclingLimit = 0;
		Info->LogMessage(IInfoLog::ELevel::Info, FString::Printf(TEXT("Disable quality cycling")));
	}

	int32 LockQuality = CVarElectraABRVODFixedStream.GetValueOnAnyThread();
	if (LockQuality && LockQuality!=QualityLockIndex)
	{
		bForceQualityLock = true;
		QualityLockIndex = LockQuality;
		Info->LogMessage(IInfoLog::ELevel::Info, FString::Printf(TEXT("Locking quality to index %d"), LockQuality));
	}
	else if (LockQuality == 0 && bForceQualityLock)
	{
		bForceQualityLock = false;
		QualityLockIndex = 0;
		Info->LogMessage(IInfoLog::ELevel::Info, FString::Printf(TEXT("Disable quality locking")));
	}
#endif
	return NextAction;
}

void FABROnDemand::SetRenderRateScale(double InNewRate)
{
	FTimeRange pr = Info->ABRGetSupportedRenderRateScale();
	if (pr.IsValid())
	{
		double MinAllowed = pr.Start.GetAsSeconds(1.0);
		double MaxAllowed = pr.End.GetAsSeconds(1.0);
		Info->ABRSetRenderRateScale(Utils::Min(Utils::Max(MinAllowed, InNewRate), MaxAllowed));
	}
}

void FABROnDemand::DebugPrint(void* pThat, void (*pPrintFN)(void* pThat, const char *pFmt, ...))
{
	const EStreamType StreamType = GetPrimaryStreamType();
	const FStreamWorkVars* WorkVars = GetWorkVars(StreamType);

	pPrintFN(pThat, "===== VoD ABR state =====");

	pPrintFN(pThat, "Buffering: %d", bIsBuffering);
	pPrintFN(pThat, "Rebuffering: %d", bIsRebuffering);
	pPrintFN(pThat, "Seeking: %d", bIsSeeking);
	pPrintFN(pThat, "Paused: %d", bIsPaused);

	pPrintFN(pThat, "Playback rate: %.3f", Info->ABRGetRenderRateScale());
	pPrintFN(pThat, "Network latency: %.3f", WorkVars->AverageLatency.GetWeightedMax(DefaultNetworkLatency));
	pPrintFN(pThat, " Num rebuffers: %d", WorkVars->NumSegmentsRebuffered);
	bool bEOS = false;
	double BufferMaxDur;
	double Dur = GetPlayablePlayerDuration(BufferMaxDur, bEOS, GetPrimaryStreamType());
	pPrintFN(pThat, "Duration avail: %.3f, EOS=%d", Dur, bEOS);
#if 0
	int32 Gain, Trend;
	bool bStable = HasStableBuffer(Gain, Trend, StreamType);
	const char* TrendChars[5] = { "dropping", "draining", "same", "gaining", "rising" };
	pPrintFN(pThat, " Buffer stable: %d %s(%d) %d%% gain", bStable, TrendChars[Trend+2], Trend, Gain);
#endif
}



} // namespace Electra
