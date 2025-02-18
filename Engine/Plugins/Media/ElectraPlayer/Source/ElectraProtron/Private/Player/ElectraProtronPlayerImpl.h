// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ElectraProtronPlayer.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Core/MediaEventSignal.h"
#include "Containers/Queue.h"
#include "Misc/TVariant.h"
#include "Misc/Optional.h"
#include "Math/Range.h"
#include "Math/RangeSet.h"
#include "Utilities/UtilitiesMP4.h"
#include "Utilities/MP4Boxes/MP4Boxes.h"
#include "Utilities/MP4Boxes/MP4Track.h"
#include "TrackFormatInfo.h"
#include "IElectraDecoder.h"
#include "IElectraDecoderResourceDelegateBase.h"
#include "IElectraPlayerDecoderResourceManager.h"
#include "Utils/MPEG/ElectraUtilsMPEGVideo.h"
#include "Utils/AudioChannelMapper.h"
#include "Decoder/VideoDecoderHelpers.h"


/**
 * Private player implementation managed through a thread-safe pointer and a worker thread
 * to not block the game thread.
 */
class FElectraProtronPlayer::FImpl : public TSharedFromThis<FElectraProtronPlayer::FImpl, ESPMode::ThreadSafe>, public FRunnable
{
public:
	// Define pointer type to get around the ',' in the name that confuses the delegate declaration macro.
	using ImplPointer = TSharedPtr<FImpl, ESPMode::ThreadSafe>;
	DECLARE_DELEGATE_OneParam(FCompletionDelegate, ImplPointer);

	FImpl();
	~FImpl();
	struct FOpenParam
	{
		FString Filename;
		TSharedPtr<FMediaSamples, ESPMode::ThreadSafe> SampleQueue;
		TSharedPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> TexturePool;
		TSharedPtr<FElectraAudioSamplePool, ESPMode::ThreadSafe> AudioSamplePool;
	};
	void Open(const FOpenParam& InParam, FCompletionDelegate InCompletionDelegate);
	void Close(FCompletionDelegate InCompletionDelegate);
	FString GetLastError();
	bool HasReachedEnd();

	// Implementation methods from FElectraProtronPlayer
	FTimespan GetDuration()
	{ return Duration; }
	FVariant GetMediaInfo(FName InInfoName);
	bool GetAudioTrackFormat(int32 InTrackIndex, int32 InFormatIndex, FMediaAudioTrackFormat& OutFormat);
	int32 GetNumTracks(EMediaTrackType InTrackType);
	int32 GetNumTrackFormats(EMediaTrackType InTrackType, int32 InTrackIndex);
	int32 GetSelectedTrack(EMediaTrackType InTrackType);
	FText GetTrackDisplayName(EMediaTrackType InTrackType, int32 InTrackIndex);
	int32 GetTrackFormat(EMediaTrackType InTrackType, int32 InTrackIndex);
	FString GetTrackLanguage(EMediaTrackType InTrackType, int32 InTrackIndex);
	FString GetTrackName(EMediaTrackType InTrackType, int32 InTrackIndex);
	bool GetVideoTrackFormat(int32 InTrackIndex, int32 InFormatIndex, FMediaVideoTrackFormat& OutFormat);
	bool SelectTrack(EMediaTrackType InTrackType, int32 InTrackIndex);
	bool SetTrackFormat(EMediaTrackType InTrackType, int32 InTrackIndex, int32 InFormatIndex);
	bool QueryCacheState(EMediaCacheState InState, TRangeSet<FTimespan>& OutTimeRanges);
	int32 GetSampleCount(EMediaCacheState InState);

	TRangeSet<float> GetSupportedRates(EMediaRateThinning InThinning);
	float GetRate();
	bool SetRate(float InRate);
	FTimespan GetTime();
	bool SetLooping(bool bInLooping);
	bool IsLooping();
	bool Seek(const FTimespan& InTime, const TSharedPtr<FMediaSamples, ESPMode::ThreadSafe>& InNewSampleQueue, int32 InNewSequenceIndex, const TOptional<int32>& InNewLoopIndex);

	void TickFetch(FTimespan InDeltaTime, FTimespan InTimecode);
	void TickInput(FTimespan InDeltaTime, FTimespan InTimecode);


	// Inherited from FRunnable
	uint32 Run() override;
	void Exit() override;

private:
	static constexpr int32 CodecTypeIndex(const ElectraProtronUtils::FCodecInfo::EType InType)
	{ return (int32) InType; }

	struct FConfig
	{
		FTimespan DurationCacheAhead { ETimespan::TicksPerSecond * 2 };
		FTimespan DurationCacheBehind { ETimespan::TicksPerSecond * 1 };
		int32 NextKeyframeThresholdMillis { 2 };
		bool bReadFirstTimecode = true;
		bool bReadSampleTimecode = true;
	};

	struct FSharedPlayParams
	{
		float DesiredPlayRate = 0.0f;
		float PlaybackDirection = 0.0f;
		bool bShouldLoop = false;
	};

	struct FSeekRequest
	{
		TSharedPtr<FMediaSamples, ESPMode::ThreadSafe> NewSampleQueue;
		FTimespan NewTime;
		int32 NewSequenceIndex = 0;
		TOptional<int32> NewLoopIndex;
	};

	struct FWorkerThreadMessage
	{
		enum class EType
		{
			Nop,
			Open,
			Terminate
		};
		struct FParamOpen
		{
			FOpenParam Param;
		};
		struct FParamTerminate
		{
		};

		EType Type = EType::Nop;
		ImplPointer Self;
		FCompletionDelegate CompletionDelegate;
		TVariant<FParamOpen, FParamTerminate> Param;
	};

	struct FTrackInfo
	{
		TArray<TWeakPtr<FTrackInfo, ESPMode::ThreadSafe>> IsReferencedByTracks;
		ElectraProtronUtils::FCodecInfo CodecInfo;
		FString HumanReadableCodecFormat;
		TSharedPtr<Electra::UtilitiesMP4::FMP4BoxTRAK, ESPMode::ThreadSafe> TrackBox;
		TSharedPtr<Electra::UtilitiesMP4::FMP4Track, ESPMode::ThreadSafe> MP4Track;
		TWeakPtr<FTrackInfo, ESPMode::ThreadSafe> ReferencedTimecodeTrack;
		uint32 TrackID = 0;
		bool bIsUsable = false;
		bool bIsKeyframeOnlyFormat = false;
		struct FFirstSampleTimecode
		{
			FString Timecode;
			FString Framerate;
			uint32 TimecodeValue = 0;
		};
		TOptional<FFirstSampleTimecode> FirstSampleTimecode;
	};

	struct FTrackSelection
	{
		int32 SelectedTrackIndex[4] {-1, -1, -1, -1};
		int32 ActiveTrackIndex[4] {-1, -1, -1, -1};
		bool bChanged = false;
	};

	struct FMP4Sample
	{
		TArray<uint8> Data;
		FTimespan DTS;
		FTimespan PTS;
		FTimespan EffectiveDTS;
		FTimespan EffectivePTS;
		FTimespan Duration;
		int64 SizeInBytes;
		int64 OffsetInFile;
		uint32 TrackID;
		uint32 SampleNumber;
		bool bIsSyncOrRap;
		TOptional<FTimecode> AssociatedTimecode;
		TOptional<FFrameRate> AssociatedTimecodeFramerate;
	};
	using FMP4SamplePtr = TSharedPtr<FMP4Sample, ESPMode::ThreadSafe>;

	struct FMP4TrackSampleBuffer
	{
		FCriticalSection Lock;
		TRangeSet<uint32> SampleRanges;
		TSortedMap<uint32, FMP4SamplePtr> SampleMap;
		TSharedPtr<FTrackInfo, ESPMode::ThreadSafe> TrackAndCodecInfo;
		uint32 TrackID;
	};
	using FMP4TrackSampleBufferPtr = TSharedPtr<FMP4TrackSampleBuffer, ESPMode::ThreadSafe>;

	using FTrackIterator = TSharedPtr<Electra::UtilitiesMP4::FMP4Track::FIterator, ESPMode::ThreadSafe>;

	void StartThread();
	void SendWorkerThreadMessage(FWorkerThreadMessage&& InMessage);

	void InternalOpen(const FString& InFilename);
	void GetTrackCodecInfo(ElectraProtronUtils::FCodecInfo& OutCodecInfo, const TSharedPtr<Electra::UtilitiesMP4::FMP4BoxTRAK, ESPMode::ThreadSafe>& InTrack, uint32 InTrackID);

	void UpdateTrackLoader(int32 InCodecTypeIndex);

	void HandleActiveTrackChanges();
	void HandleRateChanges();
	void HandleSeekRequest(const FSeekRequest& InSeekRequest);

	const int32 kCodecTrackIndexMap[(int32) ElectraProtronUtils::FCodecInfo::EType::MAX] =
	{
		CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Video),
		CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Audio),
		CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Subtitle),
		CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Timecode)
	};

	FConfig Config;

	FRunnableThread* Thread = nullptr;
	ImplPointer SelfDuringTerminate;
	FMediaEvent WorkMessageSignal;
	TQueue<FWorkerThreadMessage, EQueueMode::Mpsc> WorkMessages;
	FString LastErrorMessage;
	bool bAbort = false;
	TArray<Electra::UtilitiesMP4::FMP4BoxTreeParser> ParsedRootBoxes;

	TArray<TSharedPtr<FTrackInfo, ESPMode::ThreadSafe>> Tracks;
	TArray<TArray<int32>> UsableTrackArrayIndicesByType;

	Electra::FTimeFraction MovieDuration;
	FTimespan Duration;						// already converted `MovieDuration` for faster access
	FTrackSelection TrackSelection;
	TRangeSet<float> UnthinnedRates;
	TRangeSet<float> ThinnedRates;
	bool bAreRatesValid = false;
	FTimespan CurrentPlayPosTime;
	float CurrentRate = 0.0f;
	float IntendedRate = 0.0f;

	FCriticalSection SeekRequestLock;
	TOptional<FSeekRequest> PendingSeekRequest;

	TMap<uint32, FMP4TrackSampleBufferPtr> TrackSampleBuffers;

	TSharedPtr<FSharedPlayParams, ESPMode::ThreadSafe> SharedPlayParams;

	// ===== Loader and decoder threads =====

	DECLARE_DELEGATE_RetVal_ThreeParams(FMP4SamplePtr, FGetSampleDlg, FMP4TrackSampleBufferPtr /*FromBuffer*/, const FTrackIterator& /*AtIterator*/, int32 /*WaitMicros*/);

	class FLoaderThread : public FRunnable
	{
	public:
		FLoaderThread(const FConfig& InConfig, int32 InCodecTypeIndex)
			: Config(InConfig), LoaderTypeIndex(InCodecTypeIndex)
		{ }

		FString GetLastError()
		{ return LastErrorMessage; }

		// Inherited from FRunnable
		uint32 Run() override;

		// Thread start/stop
		void StartThread(const FString& InFilename, const TSharedPtr<FSharedPlayParams, ESPMode::ThreadSafe>& InSharedPlayParams);
		void StopThread();

		// Called by the player
		void RequestLoad(FMP4TrackSampleBufferPtr InTrackSampleBuffer, FTimespan InTime);
		TRangeSet<FTimespan> GetTimeRangesToLoad();

		// Called by the decoder
		FMP4SamplePtr GetSample(FMP4TrackSampleBufferPtr InFromBuffer, const FTrackIterator& InAtIterator, int32 InWaitMicroseconds);
	private:
		struct FOpenRequest
		{
			FString Filename;
			TSharedPtr<FSharedPlayParams, ESPMode::ThreadSafe> SharedPlayParams;
		};
		struct FLoadRequest
		{
			void Empty()
			{
				TrackSampleBuffer.Reset();
				StartAtIterator.Reset();
				UpdateAtIterator.Reset();
			}
			FMP4TrackSampleBufferPtr TrackSampleBuffer;
			FTrackIterator StartAtIterator;
			FTrackIterator UpdateAtIterator;
		};

		const FConfig& Config;
		int32 LoaderTypeIndex;

		FRunnableThread* Thread = nullptr;
		FMediaEvent WorkSignal;
		volatile bool bTerminateThread = false;

		TSharedPtr<FSharedPlayParams, ESPMode::ThreadSafe> SharedPlayParams;
		TSharedPtr<Electra::IFileDataReader, ESPMode::ThreadSafe> Reader;
		FString LastErrorMessage;

		FCriticalSection LoadRequestLock;
		FOpenRequest OpenRequest;
		FLoadRequest PendingLoadRequest;
		FLoadRequest ActiveLoadRequest;
		FCriticalSection TimeRangeLock;
		TRangeSet<FTimespan> TimeRangesToLoad;
		volatile int32 LoadRequestDirty = -1;

		enum class ELoadResult
		{
			Ok,
			Error,
			Canceled
		};

		ELoadResult Load(FMP4TrackSampleBufferPtr InTrackSampleBuffer, FTrackIterator InAtIterator);
		FMP4SamplePtr RetrieveSample(const FMP4TrackSampleBufferPtr& InTrackSampleBuffer, const FTrackIterator& InSampleIt, const FTrackIterator& InOptionalTimecodeIt, const ElectraProtronUtils::FCodecInfo::FTMCDTimecode& InTimecodeInfo);

		struct FSampleRange
		{
			TRangeSet<FTimespan> TimeRanges;
			TRangeSet<uint32> SampleRanges;
			int32 NumSamplesAfter = 0;
			int32 NumSamplesBefore = 0;
			int32 NumRemainingToLoadAfter = 0;
			int32 NumRemainingToLoadBefore = 0;
		};
		void CalcRangeToLoad(FSampleRange& OutRange, const FMP4TrackSampleBufferPtr& InTrackSampleBuffer, const FTrackIterator& InSampleIt);

		void GetUnreferencedFrames(TArray<uint32>& OutFramesToRemove, const FMP4TrackSampleBufferPtr& InTrackSampleBuffer, const FSampleRange& InActiveSampleRange);
	};

	class FDecoderThread : public FRunnable
	{
	public:
		FDecoderThread(const FConfig& InConfig, int32 InCodecTypeIndex)
			: Config(InConfig), DecoderTypeIndex(InCodecTypeIndex)
		{
			VideoDecoderOutputPool = FVideoPool::Create();
		}

		// Inherited from FRunnable
		uint32 Run() override;

		void StartThread(const FOpenParam& InParam, const TSharedPtr<FSharedPlayParams, ESPMode::ThreadSafe>& InSharedPlayParams);
		void StopThread();

		FString GetLastError()
		{ return LastErrorMessage; }

		// Sets playback rate.
		void SetRate(float InNewRate);
		// Whether or not to loop.
		bool SetLooping(bool bInLooping);

		// Did decoding reach the last sample (or first sample when going in reverse)?
		bool HasReachedEnd();

		// Pauses decoding. Used when switching buffers or setting a new position.
		void Pause();
		// Resumes decoding. Decoder starts in paused state and needs to be resumed after setting buffer and time.
		void Resume();
		// Set the buffer to get the samples to decode from.
		void SetSampleBuffer(const FMP4TrackSampleBufferPtr& InTrackSampleBuffer, FGetSampleDlg InGetSampleDelegate);
		void DisconnectSampleBuffer();

		bool IsPaused();
		void PauseForSeek();
		void ResumeAfterSeek();
		bool IsPausedForSeek();
		void SetTime(FTimespan InTime, int32 InSeqIdx, TOptional<int32> InLoopIdx);
		void SetEstimatedPlaybackTime(FTimespan InTime);

		void Flush(const TSharedPtr<FMediaEvent, ESPMode::ThreadSafe>& InFlushedSignal);
		void SetSampleQueue(const TSharedPtr<FMediaSamples, ESPMode::ThreadSafe>& InNewSampleQueue);
	private:

		void UpdateTrackIterator(const FTimespan& InForTime);
		void StepTrackIterator(bool bPerformFlush);
		bool CreateDecoder();
		void DestroyDecoder();
		void DecodeOneFrame();
		void HandleOutputFrame();
		void FlushForEndOrLooping();
		void PerformFlush();

		struct FInDecoder
		{
			TMap<FString, FVariant> CSDOptions;
			IElectraDecoder::FInputAccessUnit DecAU;
			TSharedPtr<IElectraDecoderBitstreamInfo, ESPMode::ThreadSafe> BSI;
			FMP4SamplePtr Sample;
			TArray<uint8> DataCopy;
			int32 SequenceIndex = 0;
			int32 LoopIndex = 0;
		};

		struct FPendingBufferChange
		{
			FCriticalSection Lock;
			TSharedPtr<FMP4TrackSampleBuffer, ESPMode::ThreadSafe> NewTrackSampleBuffer;
			FGetSampleDlg NewGetSampleDelegate;
			bool bIsSet = false;
		};

		struct FPendingSeek
		{
			FCriticalSection Lock;
			FTimespan NewTime;
			int32 NewSeqIdx = 0;
			TOptional<int32> NewLoopIdx;
			bool bIsSet = false;
		};

		const FConfig& Config;
		int32 DecoderTypeIndex;
		FRunnableThread* Thread = nullptr;
		FMediaEvent WorkSignal;
		bool bTerminate = false;
		FString LastErrorMessage;

		FOpenParam Params;
		TSharedPtr<FSharedPlayParams, ESPMode::ThreadSafe> SharedPlayParams;
		TSharedPtr<FElectraProtronPlayer::FImpl::FMP4TrackSampleBuffer, ESPMode::ThreadSafe> TrackSampleBuffer;
		FGetSampleDlg GetSampleDelegate;
		FTrackIterator TrackIterator;
		FTimespan FirstSampleEffectiveStartTime;
		FTimespan LatestSampleEffectiveEndTime;

		FCriticalSection TimeLock;
		FTimespan CurrentTime;
		float CurrentRate = 0.0f;
		float IntendedRate = 0.0f;
		float PlaybackDirection = 0.0f;
		bool bShouldLoop = false;
		bool bReachedEnd = false;
		volatile bool bIsPaused = true;
		volatile bool bPausedForSeek = false;

		TSharedPtr<FMediaEvent, ESPMode::ThreadSafe> FlushedSignal;
		volatile bool bFlushPending = false;
		volatile bool bIsDrainingAtEOS = false;

		FPendingBufferChange PendingBufferChange;

		FPendingSeek PendingSeek;
		TOptional<FTimespan> SeekTimeToHandleTo;
		TOptional<FTimespan> SeekTimeToDecodeTo;
		int32 SeekTimeNumFramesDecoded = 0;
		int32 SeekTimeNumFramesSkipped = 0;

		TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe> DecoderInstance;
		TSharedPtr<IElectraDecoderBitstreamProcessor, ESPMode::ThreadSafe> DecoderBitstreamProcessor;

		TMap<FString, FVariant> CurrentCodecSpecificData;
		TSharedPtr<Electra::IVideoDecoderResourceDelegate, ESPMode::ThreadSafe> VideoResourceDelegate;
		IElectraDecoderResourceDelegateBase::IDecoderPlatformResource* PlatformResource = nullptr;
		TUniquePtr<FInDecoder> CurrentInputSample;
		TSharedPtr<IElectraDecoderOutput, ESPMode::ThreadSafe> CurrentDecoderOutput;
		TUniquePtr<FInDecoder> InputForCurrentDecoderOutput;
		TMap<uint64, TUniquePtr<FInDecoder>> InDecoderInput;
		TOptional<Electra::MPEG::FColorimetryHelper> CurrentColorimetry;
		TOptional<Electra::MPEG::FHDRHelper> CurrentHDR;
		Electra::FAudioChannelMapper AudioChannelMapper;

		uint64 NextUserValue = 0;
		int32 SequenceIndex = 0;
		int32 LoopIndex = 0;
		bool bWaitForSyncSample = true;
		bool bWarnedMissingSyncSample = false;

		using FVideoPool = TDecoderOutputObjectPool<FVideoDecoderOutput, FElectraPlayerDecoderResourceManager::FVideo>;
		TSharedPtr<FVideoPool, ESPMode::ThreadSafe> VideoDecoderOutputPool;
	};

	FLoaderThread VideoLoaderThread {Config, CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Video)};
	FLoaderThread AudioLoaderThread {Config, CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Audio)};

	FDecoderThread VideoDecoderThread {Config, CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Video)};
	FDecoderThread AudioDecoderThread {Config, CodecTypeIndex(ElectraProtronUtils::FCodecInfo::EType::Audio)};
};
