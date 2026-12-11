// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProperties.h"
#include "IMediaCache.h"
#include "IMediaClock.h"
#include "IMediaClockDriver.h"
#include "IMediaControls.h"
#include "IMediaEventSink.h"
#include "IMediaModule.h"
#include "IMediaPlayer.h"
#include "IMediaPlayerFactory.h"
#include "IMediaTextureSample.h"
#include "IMediaTimeSource.h"
#include "IMediaTracks.h"
#include "IMediaView.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/RangeSet.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlayerTestEventRecorder.h"
#include "MediaPlaylist.h"
#include "MediaSampleQueue.h"
#include "MediaSamples.h"
#include "Misc/Guid.h"
#include "Misc/Timespan.h"
#include "Modules/ModuleManager.h"
#include "StreamMediaSource.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

/**
 * A scriptable player plug-in for the media player contract tests: a fake IMediaPlayer and IMediaPlayerFactory registered
 * with the Media module, and a rig that runs UMediaPlayers on a local media clock, so a test decides when each frame runs.
 */
namespace UE::MediaTestSupport
{
	/** Duration of the engine frame the rig runs by default. */
	inline const FTimespan FrameTime = FTimespan::FromSeconds(1.0 / 60.0);

	/** How a fake player answers Open. */
	enum class EFakeOpenMode : uint8
	{
		/** Reports the tracks and the open from inside Open, as a player that opens synchronously. */
		Immediate,
		/** Waits for CompleteOpen or FailOpen, as a player that opens on its own thread. */
		Deferred,
	};

	struct FFakePlayerConfig
	{
		bool bUsePlaybackTimingV2 = true;
		bool bAllowShutdownOnClose = true;
		bool bCanBlockOnFetch = false;
		bool bHasVideoTrack = true;

		/** One 48 kHz stereo audio track, for tests that attach an audio sink. */
		bool bHasAudioTrack = false;

		/** V1 players report the end of a seek with SeekCompleted. */
		bool bReportSeekCompleted = true;

		EFakeOpenMode OpenMode = EFakeOpenMode::Immediate;
		FTimespan Duration = FTimespan::FromSeconds(10.0);
		FIntPoint VideoDim = FIntPoint(64, 32);
		float FrameRate = 30.0f;

		/** Rates other than zero the player accepts. */
		TRangeSet<float> SupportedRates;

		/** Open accepts these URLs, then fails them on the next TickInput, as a player whose open fails on its own thread. */
		TSet<FString> UrlsFailingOnNextTick;

		/** Open returns false for these URLs. */
		TSet<FString> RejectedUrls;

		FFakePlayerConfig()
		{
			SupportedRates.Add(TRange<float>::Inclusive(0.0f, 2.0f));
		}
	};

	/** A solid frame in a CPU buffer, as a player without GPU output delivers it. */
	class FFakeVideoSample : public IMediaTextureSample
	{
	public:

		FFakeVideoSample(const FIntPoint& InDim, const FMediaTimeStamp& InTime, const FTimespan& InDuration, const FColor& InColor)
			: Dim(InDim)
			, Time(InTime)
			, Duration(InDuration)
		{
			Pixels.Init(InColor, InDim.X * InDim.Y);
		}

		virtual const void* GetBuffer() override
		{
			return Pixels.GetData();
		}

		virtual FIntPoint GetDim() const override
		{
			return Dim;
		}

		virtual FTimespan GetDuration() const override
		{
			return Duration;
		}

		virtual EMediaTextureSampleFormat GetFormat() const override
		{
			return EMediaTextureSampleFormat::CharBGRA;
		}

		virtual FIntPoint GetOutputDim() const override
		{
			return Dim;
		}

		virtual uint32 GetStride() const override
		{
			return Dim.X * sizeof(FColor);
		}

		virtual FRHITexture* GetTexture() const override
		{
			return nullptr;
		}

		virtual FMediaTimeStamp GetTime() const override
		{
			return Time;
		}

		virtual bool IsCacheable() const override
		{
			return false;
		}

		virtual bool IsOutputSrgb() const override
		{
			return true;
		}

	private:

		TArray<FColor> Pixels;
		FIntPoint Dim;
		FMediaTimeStamp Time;
		FTimespan Duration;
	};

	/**
	 * A player plug-in driven by the test: it changes state and raises events the way real players do, records what the
	 * facade asks of it, and delivers the video frames it is given. Game thread only, except what the media ticker reads.
	 */
	class FFakeMediaPlayer
		: public IMediaPlayer
		, public IMediaCache
		, public IMediaControls
		, public IMediaTracks
		, public IMediaView
	{
	public:

		FFakeMediaPlayer(IMediaEventSink& InEventSink, const FGuid& InPluginGuid, const FFakePlayerConfig& InConfig)
			: Config(InConfig)
			, EventSink(InEventSink)
			, PluginGuid(InPluginGuid)
			, Samples(MaxQueuedSamples, MaxQueuedSamples, MaxQueuedSamples, MaxQueuedSamples, MaxQueuedSamples)
		{
		}

		/** Room for every frame a test queues up front: the default queues hold four and silently drop the rest. */
		static constexpr uint32 MaxQueuedSamples = 128;

		//~ Test controls

		/** Finishes a deferred open: the tracks are known, then the media is open. */
		void CompleteOpen()
		{
			if (State != EMediaState::Preparing)
			{
				return;
			}
			State = EMediaState::Stopped;
			EventSink.ReceiveMediaEvent(EMediaEvent::TracksChanged);
			EventSink.ReceiveMediaEvent(EMediaEvent::MediaOpened);
		}

		/** Fails a pending open, as a player does when the media cannot be read. */
		void FailOpen()
		{
			if (State != EMediaState::Preparing)
			{
				return;
			}
			Url.Empty();
			State = EMediaState::Error;
			bFailOpenOnNextTick = false;
			EventSink.ReceiveMediaEvent(EMediaEvent::MediaOpenFailed);
		}

		/** Playback reaches the end: a looping player starts over without an event, others stop and report it. */
		void ReachEnd()
		{
			if (bLooping)
			{
				TimeTicks = 0;
				return;
			}
			TimeTicks = Config.Duration.GetTicks();
			Rate = 0.0f;
			State = EMediaState::Stopped;
			EventSink.ReceiveMediaEvent(EMediaEvent::PlaybackEndReached);
		}

		/** Queues a video frame stamped with the sequence index of the latest seek, as V2 timing requires. */
		void AddVideoFrame(const FTimespan& InTime, const FTimespan& InDuration, const FColor& InColor = FColor::Red)
		{
			AddVideoFrame(InTime, InDuration, InColor, Config.VideoDim);
		}

		void AddVideoFrame(const FTimespan& InTime, const FTimespan& InDuration, const FColor& InColor, const FIntPoint& InDim)
		{
			Samples.AddVideo(MakeShared<FFakeVideoSample, ESPMode::ThreadSafe>(InDim, FMediaTimeStamp(InTime, SequenceIndex, 0), InDuration, InColor));
		}

		/** The playback time a V1 player reports. */
		void SetPlayerTime(const FTimespan& InTime)
		{
			TimeTicks = InTime.GetTicks();
		}

		void RaiseEvent(EMediaEvent InEvent)
		{
			EventSink.ReceiveMediaEvent(InEvent);
		}

		FMediaSamples& GetFakeSamples()
		{
			return Samples;
		}

		int32 GetSequenceIndex() const
		{
			return SequenceIndex;
		}

		//~ What the facade asked for

		int32 NumOpenCalls = 0;
		int32 NumCloseCalls = 0;
		int32 NumTickInputs = 0;

		/** TickInput calls the facade makes while it blocks on a frame, which carry no time code. */
		int32 NumBlockingTickInputs = 0;

		TArray<FString> OpenedUrls;
		TArray<float> RateRequests;
		TArray<FTimespan> SeekRequests;

		//~ IMediaPlayer

		using IMediaPlayer::Open;

		virtual void Close() override
		{
			++NumCloseCalls;
			if (Url.IsEmpty())
			{
				return;
			}
			Url.Empty();
			State = EMediaState::Closed;
			Rate = 0.0f;
			bFailOpenOnNextTick = false;
			Samples.FlushSamples();
			EventSink.ReceiveMediaEvent(EMediaEvent::MediaClosed);
		}

		virtual IMediaCache& GetCache() override
		{
			return *this;
		}

		virtual IMediaControls& GetControls() override
		{
			return *this;
		}

		virtual FString GetInfo() const override
		{
			return FString();
		}

		virtual FGuid GetPlayerPluginGUID() const override
		{
			return PluginGuid;
		}

		virtual IMediaSamples& GetSamples() override
		{
			return Samples;
		}

		virtual IMediaTracks& GetTracks() override
		{
			return *this;
		}

		virtual FString GetUrl() const override
		{
			return Url;
		}

		virtual IMediaView& GetView() override
		{
			return *this;
		}

		virtual bool Open(const FString& InUrl, const IMediaOptions* Options) override
		{
			++NumOpenCalls;
			OpenedUrls.Add(InUrl);
			if (Config.RejectedUrls.Contains(InUrl))
			{
				return false;
			}

			Url = InUrl;
			State = EMediaState::Preparing;
			Rate = 0.0f;
			TimeTicks = 0;
			SequenceIndex = 0;
			SelectedVideoTrack = INDEX_NONE;
			SelectedAudioTrack = INDEX_NONE;
			Samples.FlushSamples();
			// A seek of the previous media raised the lowest sequence index the queues accept; this media starts at 0.
			Samples.SetMinExpectedNextSequenceIndex(TOptional<int32>());

			bFailOpenOnNextTick = Config.UrlsFailingOnNextTick.Contains(InUrl);
			if (!bFailOpenOnNextTick && (Config.OpenMode == EFakeOpenMode::Immediate))
			{
				CompleteOpen();
			}
			return true;
		}

		virtual bool Open(const TSharedRef<FArchive, ESPMode::ThreadSafe>& Archive, const FString& OriginalUrl, const IMediaOptions* Options) override
		{
			return false;
		}

		virtual bool GetPlayerFeatureFlag(EFeatureFlag Flag) const override
		{
			switch (Flag)
			{
			case EFeatureFlag::UsePlaybackTimingV2:
				return Config.bUsePlaybackTimingV2;
			case EFeatureFlag::AllowShutdownOnClose:
				return Config.bAllowShutdownOnClose;
			case EFeatureFlag::IsTrackSwitchSeamless:
				return true;
			default:
				return false;
			}
		}

		virtual void TickInput(FTimespan DeltaTime, FTimespan Timecode) override
		{
			++NumTickInputs;
			if (Timecode == FTimespan::MinValue())
			{
				++NumBlockingTickInputs;
			}
			if (bFailOpenOnNextTick)
			{
				bFailOpenOnNextTick = false;
				FailOpen();
			}
		}

		//~ IMediaControls

		virtual bool CanControl(EMediaControl Control) const override
		{
			switch (Control)
			{
			case EMediaControl::BlockOnFetch:
				return Config.bCanBlockOnFetch;
			case EMediaControl::Pause:
				return State == EMediaState::Playing;
			case EMediaControl::Resume:
				return (State == EMediaState::Paused) || (State == EMediaState::Stopped);
			case EMediaControl::Scrub:
			case EMediaControl::Seek:
				return IsOpen();
			default:
				return false;
			}
		}

		virtual FTimespan GetDuration() const override
		{
			return Config.Duration;
		}

		virtual float GetRate() const override
		{
			return Rate;
		}

		virtual EMediaState GetState() const override
		{
			return State;
		}

		virtual EMediaStatus GetStatus() const override
		{
			return EMediaStatus::None;
		}

		virtual TRangeSet<float> GetSupportedRates(EMediaRateThinning Thinning) const override
		{
			return Config.SupportedRates;
		}

		virtual FTimespan GetTime() const override
		{
			return FTimespan(TimeTicks.load());
		}

		virtual bool IsLooping() const override
		{
			return bLooping;
		}

		virtual bool Seek(const FTimespan& InTime) override
		{
			return Seek(InTime, FMediaSeekParams());
		}

		virtual bool Seek(const FTimespan& InTime, const FMediaSeekParams& InAdditionalParams) override
		{
			if (!IsOpen())
			{
				return false;
			}
			SeekRequests.Add(InTime);
			if (InAdditionalParams.NewSequenceIndex.IsSet())
			{
				SequenceIndex = InAdditionalParams.NewSequenceIndex.GetValue();
			}
			TimeTicks = InTime.GetTicks();
			if (!Config.bUsePlaybackTimingV2 && Config.bReportSeekCompleted)
			{
				EventSink.ReceiveMediaEvent(EMediaEvent::SeekCompleted);
			}
			return true;
		}

		virtual bool SetLooping(bool bInLooping) override
		{
			bLooping = bInLooping;
			return true;
		}

		virtual bool SetRate(float InRate) override
		{
			RateRequests.Add(InRate);
			if (!IsOpen() || ((InRate != 0.0f) && !Config.SupportedRates.Contains(InRate)))
			{
				return false;
			}

			const bool bWasPlaying = (State == EMediaState::Playing);
			Rate = InRate;
			if (InRate != 0.0f)
			{
				State = EMediaState::Playing;
				if (!bWasPlaying)
				{
					EventSink.ReceiveMediaEvent(EMediaEvent::PlaybackResumed);
				}
			}
			else if (bWasPlaying)
			{
				State = EMediaState::Paused;
				EventSink.ReceiveMediaEvent(EMediaEvent::PlaybackSuspended);
			}
			return true;
		}

		//~ IMediaTracks

		virtual bool GetAudioTrackFormat(int32 TrackIndex, int32 FormatIndex, FMediaAudioTrackFormat& OutFormat) const override
		{
			if ((TrackIndex != 0) || (FormatIndex != 0) || (GetNumTracks(EMediaTrackType::Audio) == 0))
			{
				return false;
			}
			OutFormat.BitsPerSample = 16;
			OutFormat.NumChannels = 2;
			OutFormat.SampleRate = 48000;
			OutFormat.TypeName = TEXT("FakePCM");
			return true;
		}

		virtual int32 GetNumTracks(EMediaTrackType TrackType) const override
		{
			if (!IsOpen())
			{
				return 0;
			}
			if (TrackType == EMediaTrackType::Video)
			{
				return Config.bHasVideoTrack ? 1 : 0;
			}
			return ((TrackType == EMediaTrackType::Audio) && Config.bHasAudioTrack) ? 1 : 0;
		}

		virtual int32 GetNumTrackFormats(EMediaTrackType TrackType, int32 TrackIndex) const override
		{
			return ((TrackIndex >= 0) && (TrackIndex < GetNumTracks(TrackType))) ? 1 : 0;
		}

		virtual int32 GetSelectedTrack(EMediaTrackType TrackType) const override
		{
			if (TrackType == EMediaTrackType::Video)
			{
				return SelectedVideoTrack;
			}
			return (TrackType == EMediaTrackType::Audio) ? SelectedAudioTrack : INDEX_NONE;
		}

		virtual FText GetTrackDisplayName(EMediaTrackType TrackType, int32 TrackIndex) const override
		{
			return FText::GetEmpty();
		}

		virtual int32 GetTrackFormat(EMediaTrackType TrackType, int32 TrackIndex) const override
		{
			return ((TrackIndex >= 0) && (TrackIndex < GetNumTracks(TrackType))) ? 0 : INDEX_NONE;
		}

		virtual FString GetTrackLanguage(EMediaTrackType TrackType, int32 TrackIndex) const override
		{
			return FString(TEXT("und"));
		}

		virtual FString GetTrackName(EMediaTrackType TrackType, int32 TrackIndex) const override
		{
			return FString();
		}

		virtual bool GetVideoTrackFormat(int32 TrackIndex, int32 FormatIndex, FMediaVideoTrackFormat& OutFormat) const override
		{
			if ((TrackIndex != 0) || (FormatIndex != 0) || (GetNumTracks(EMediaTrackType::Video) == 0))
			{
				return false;
			}
			OutFormat.Dim = Config.VideoDim;
			OutFormat.FrameRate = Config.FrameRate;
			OutFormat.FrameRates = TRange<float>(Config.FrameRate);
			OutFormat.TypeName = TEXT("FakeBGRA");
			return true;
		}

		virtual bool SelectTrack(EMediaTrackType TrackType, int32 TrackIndex) override
		{
			if (TrackIndex == INDEX_NONE)
			{
				if (TrackType == EMediaTrackType::Video)
				{
					SelectedVideoTrack = INDEX_NONE;
				}
				else if (TrackType == EMediaTrackType::Audio)
				{
					SelectedAudioTrack = INDEX_NONE;
				}
				return true;
			}
			if (((TrackType != EMediaTrackType::Video) && (TrackType != EMediaTrackType::Audio)) || (TrackIndex < 0) || (TrackIndex >= GetNumTracks(TrackType)))
			{
				return false;
			}
			if (TrackType == EMediaTrackType::Video)
			{
				SelectedVideoTrack = TrackIndex;
			}
			else
			{
				SelectedAudioTrack = TrackIndex;
			}
			return true;
		}

		virtual bool SetTrackFormat(EMediaTrackType TrackType, int32 TrackIndex, int32 FormatIndex) override
		{
			return false;
		}

	private:

		bool IsOpen() const
		{
			return (State == EMediaState::Stopped) || (State == EMediaState::Paused) || (State == EMediaState::Playing);
		}

		FFakePlayerConfig Config;
		IMediaEventSink& EventSink;
		FGuid PluginGuid;
		FMediaSamples Samples;
		FString Url;
		EMediaState State = EMediaState::Closed;
		float Rate = 0.0f;
		/** Ticks of the playback time: written on the game thread, read on the media ticker thread by V1 facades. */
		std::atomic<int64> TimeTicks{0};
		int32 SequenceIndex = 0;
		int32 SelectedVideoTrack = INDEX_NONE;
		int32 SelectedAudioTrack = INDEX_NONE;
		bool bLooping = false;
		bool bFailOpenOnNextTick = false;
	};

	/** Creates fake players for the URLs that start with its scheme, with the score and platforms a test gives it. */
	class FFakePlayerFactory : public IMediaPlayerFactory
	{
	public:

		FFakePlayerFactory(FName InPlayerName, const FString& InUrlScheme, int32 InScore)
			: Score(InScore)
			, PlayerName(InPlayerName)
			, UrlScheme(InUrlScheme)
			, Guid(FGuid::NewGuid())
		{
			Platforms.Add(FString(FPlatformProperties::IniPlatformName()));
		}

		virtual bool CanPlayUrl(const FString& Url, const IMediaOptions* Options, TArray<FText>* OutWarnings, TArray<FText>* OutErrors) const override
		{
			++NumCanPlayUrlCalls;
			return Url.StartsWith(UrlScheme);
		}

		virtual int32 GetPlayabilityConfidenceScore(const FString& Url, const IMediaOptions* Options, TArray<FText>* OutWarnings, TArray<FText>* OutErrors) const override
		{
			return Url.StartsWith(UrlScheme) ? Score : 0;
		}

		virtual TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> CreatePlayer(IMediaEventSink& EventSink) override
		{
			++NumCreatePlayerCalls;
			if (NumCreateFailures > 0)
			{
				--NumCreateFailures;
				return nullptr;
			}
			const TSharedRef<FFakeMediaPlayer, ESPMode::ThreadSafe> NewPlayer = MakeShared<FFakeMediaPlayer, ESPMode::ThreadSafe>(EventSink, Guid, PlayerConfig);
			LastPlayer = NewPlayer;
			CreatedPlayers.Add(NewPlayer);
			return NewPlayer;
		}

		virtual FText GetDisplayName() const override
		{
			return FText::FromName(PlayerName);
		}

		virtual FName GetPlayerName() const override
		{
			return PlayerName;
		}

		virtual FGuid GetPlayerPluginGUID() const override
		{
			return Guid;
		}

		virtual const TArray<FString>& GetSupportedPlatforms() const override
		{
			return Platforms;
		}

		virtual bool SupportsFeature(EMediaFeature Feature) const override
		{
			return false;
		}

		/** Settings of the players created from now on. */
		FFakePlayerConfig PlayerConfig;

		/** Platforms the factory reports: the running one unless a test changes it. */
		TArray<FString> Platforms;

		int32 Score;

		/** CreatePlayer returns nullptr this many times, as a plug-in out of decoders does. */
		int32 NumCreateFailures = 0;

		mutable int32 NumCanPlayUrlCalls = 0;
		int32 NumCreatePlayerCalls = 0;

		/** Held weakly: the facade owns its player, and tests check when it lets go. */
		TWeakPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> LastPlayer;
		TArray<TWeakPtr<FFakeMediaPlayer, ESPMode::ThreadSafe>> CreatedPlayers;

	private:

		FName PlayerName;
		FString UrlScheme;
		FGuid Guid;
	};

	/**
	 * Registers fake factories and creates UMediaPlayers on a local media clock, with their events recorded. Undoes all of it
	 * on destruction. Nothing ticks the players but Tick, so a test decides what happens in each frame.
	 */
	class FPlayerTestRig
	{
	public:

		explicit FPlayerTestRig(FAutomationTestBase& InTest)
			: Test(InTest)
			, MediaModule(FModuleManager::LoadModulePtr<IMediaModule>("Media"))
			, Driver(UE::Media::CreateClock())
		{
			if (MediaModule == nullptr)
			{
				Test.AddError(TEXT("The Media module is not loaded."));
				return;
			}

			// A lifecycle manager may defer opens, while these tests need the fake player as soon as Open returns. Projects
			// install one at startup, so it is set aside for the test rather than skipping it.
			SavedLifecycleManager = MediaModule->GetPlayerLifecycleManagerDelegate();
			MediaModule->SetPlayerLifecycleManagerDelegate(nullptr);

			// Each frame's delta is the step from the previous time code.
			Driver->UpdateTimecode(Timecode, false);
			bIsReady = true;
		}

		~FPlayerTestRig()
		{
			// Media players keep their native player until garbage collection: retire them while their factories are known.
			for (TStrongObjectPtr<UMediaPlayer>& MediaPlayer : MediaPlayers)
			{
				if (MediaPlayer.IsValid())
				{
					MediaPlayer->CleanUpBeforeDestroy();
					MediaPlayer->MarkAsGarbage();
				}
			}
			MediaPlayers.Reset();
			Recorders.Reset();
			KeptObjects.Reset();

			if (MediaModule != nullptr)
			{
				for (FFakePlayerFactory* Factory : RegisteredFactories)
				{
					MediaModule->UnregisterPlayerFactory(*Factory);
				}
				MediaModule->SetPlayerLifecycleManagerDelegate(SavedLifecycleManager);
			}
		}

		FPlayerTestRig(const FPlayerTestRig&) = delete;
		FPlayerTestRig& operator=(const FPlayerTestRig&) = delete;

		/** False when the test cannot run here; the reason is already reported. */
		bool IsReady() const
		{
			return bIsReady;
		}

		/** Registers a factory for URLs starting with InUrlScheme. */
		FFakePlayerFactory& AddFactory(FName InPlayerName, const FString& InUrlScheme, int32 InScore = 100)
		{
			FFakePlayerFactory& Factory = *Factories.Add_GetRef(MakeUnique<FFakePlayerFactory>(InPlayerName, InUrlScheme, InScore));
			RegisterFactory(Factory);
			return Factory;
		}

		void RegisterFactory(FFakePlayerFactory& InFactory)
		{
			MediaModule->RegisterPlayerFactory(InFactory);
			RegisteredFactories.AddUnique(&InFactory);
		}

		/** Unregisters a factory, as a player plug-in does when it unloads. */
		void UnregisterFactory(FFakePlayerFactory& InFactory)
		{
			MediaModule->UnregisterPlayerFactory(InFactory);
			RegisteredFactories.Remove(&InFactory);
		}

		/** A media player on the rig's clock, with its events recorded. */
		UMediaPlayer* CreateMediaPlayer(bool bInPlayOnOpen = true)
		{
			UMediaPlayer* MediaPlayer = NewObject<UMediaPlayer>(GetTransientPackage());
			MediaPlayer->PlayOnOpen = bInPlayOnOpen;
			MediaPlayer->SetMediaClock(Driver->GetClock());

			UMediaPlayerTestEventRecorder* Recorder = NewObject<UMediaPlayerTestEventRecorder>(GetTransientPackage());
			Recorder->Bind(MediaPlayer);

			MediaPlayers.Emplace(MediaPlayer);
			Recorders.Emplace(Recorder);
			return MediaPlayer;
		}

		/** Drops the rig's references to a media player, so that garbage collection can destroy it. */
		void ForgetMediaPlayer(const UMediaPlayer* InMediaPlayer)
		{
			for (TStrongObjectPtr<UMediaPlayer>& MediaPlayer : MediaPlayers)
			{
				if (MediaPlayer.Get() == InMediaPlayer)
				{
					MediaPlayer.Reset();
				}
			}
		}

		/** The events of a player created by CreateMediaPlayer. */
		UMediaPlayerTestEventRecorder& GetEvents(const UMediaPlayer* InMediaPlayer)
		{
			const int32 Index = MediaPlayers.IndexOfByPredicate([InMediaPlayer](const TStrongObjectPtr<UMediaPlayer>& MediaPlayer)
			{
				return MediaPlayer.Get() == InMediaPlayer;
			});
			check(Index != INDEX_NONE);
			return *Recorders[Index];
		}

		UStreamMediaSource* MakeSource(const FString& InUrl)
		{
			UStreamMediaSource* Source = NewObject<UStreamMediaSource>(GetTransientPackage());
			Source->StreamUrl = InUrl;
			KeptObjects.Emplace(Source);
			return Source;
		}

		UMediaPlaylist* MakePlaylist(TConstArrayView<FString> InUrls)
		{
			UMediaPlaylist* Playlist = NewObject<UMediaPlaylist>(GetTransientPackage());
			for (const FString& Url : InUrls)
			{
				Playlist->Add(MakeSource(Url));
			}
			KeptObjects.Emplace(Playlist);
			return Playlist;
		}

		/** Gives the media player's facade a video sink, which V2 timing needs to deliver frames and land seeks. */
		TSharedRef<FMediaTextureSampleQueue, ESPMode::ThreadSafe> AddVideoSink(UMediaPlayer* InMediaPlayer)
		{
			const TSharedRef<FMediaTextureSampleQueue, ESPMode::ThreadSafe> Sink = MakeShared<FMediaTextureSampleQueue, ESPMode::ThreadSafe>();
			InMediaPlayer->GetPlayerFacade()->AddVideoSampleSink(Sink);
			VideoSinks.Add(Sink);
			return Sink;
		}

		/** Runs engine frames on the rig's clock: each one advances the time code by InDeltaTime, then runs every stage. */
		void Tick(int32 InNumFrames = 1, FTimespan InDeltaTime = FrameTime)
		{
			for (int32 Frame = 0; Frame < InNumFrames; ++Frame)
			{
				Timecode += InDeltaTime;
				Driver->UpdateTimecode(Timecode, false);
				Driver->TickInput();
				Driver->TickFetch();
				Driver->TickRender();
				Driver->TickOutput();
			}
		}

		IMediaModule& GetMediaModule() const
		{
			check(MediaModule != nullptr);
			return *MediaModule;
		}

		const TSharedRef<IMediaClockDriver, ESPMode::ThreadSafe>& GetClockDriver() const
		{
			return Driver;
		}

	private:

		FAutomationTestBase& Test;
		IMediaModule* MediaModule;
		IMediaPlayerLifecycleManagerDelegate* SavedLifecycleManager = nullptr;
		TSharedRef<IMediaClockDriver, ESPMode::ThreadSafe> Driver;
		FTimespan Timecode = FTimespan::FromSeconds(1.0);
		bool bIsReady = false;

		TArray<TUniquePtr<FFakePlayerFactory>> Factories;
		TArray<FFakePlayerFactory*> RegisteredFactories;
		TArray<TStrongObjectPtr<UMediaPlayer>> MediaPlayers;
		TArray<TStrongObjectPtr<UMediaPlayerTestEventRecorder>> Recorders;
		TArray<TStrongObjectPtr<UObject>> KeptObjects;
		TArray<TSharedRef<FMediaTextureSampleQueue, ESPMode::ThreadSafe>> VideoSinks;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
