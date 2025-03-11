// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneMediaTemplate.h"

#include "IMediaAssetsModule.h"
#include "IMediaCache.h"
#include "Math/UnrealMathUtility.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlayerProxyInterface.h"
#include "MediaSoundComponent.h"
#include "MediaSource.h"
#include "MediaSourceOptions.h"
#include "MediaTexture.h"
#include "UObject/Package.h"
#include "UObject/GCObject.h"

#include "MovieSceneMediaData.h"
#include "MovieSceneMediaPlayerStore.h"
#include "MovieSceneMediaSection.h"
#include "MovieSceneMediaTrack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneMediaTemplate)


#define MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION 0

static TAutoConsoleVariable<bool> CVarBlockOnFetchScrub(
	TEXT("MediaTrack.BlockOnFetchScrub"),
	false,	// Should be disabled by default, but can be re-enabled in case of undesirable side effects in some use cases.
	TEXT("Enable/Disable BlockOnFetch while scrubbing."),
	ECVF_Default);

/* Local helpers
 *****************************************************************************/

struct FMediaSectionBaseMediaSourceOptions
{
	FMediaSourceCacheSettings CacheSettings;
};

namespace FMediaSectionBaseMediaUtils
{
	FMediaSourceCacheSettings GetCurrentCacheSettingsFromPlayer(const UMediaPlayer* InPlayer)
	{
		FMediaSourceCacheSettings cs;
		if (InPlayer)
		{
			TOptional<FMediaPlayerOptions> ActivePlayerOptions = InPlayer->GetPlayerFacade()->ActivePlayerOptions;
			if (ActivePlayerOptions.IsSet() 
				&& ActivePlayerOptions.GetValue().InternalCustomOptions.Contains(MediaPlayerOptionValues::ImgMediaSmartCacheEnabled())
				&& ActivePlayerOptions.GetValue().InternalCustomOptions.Contains(MediaPlayerOptionValues::ImgMediaSmartCacheTimeToLookAhead()))
			{
				const FVariant vEnabled = ActivePlayerOptions.GetValue().InternalCustomOptions[MediaPlayerOptionValues::ImgMediaSmartCacheEnabled()];
				const FVariant vTTLA = ActivePlayerOptions.GetValue().InternalCustomOptions[MediaPlayerOptionValues::ImgMediaSmartCacheTimeToLookAhead()];
				if (vEnabled.GetType() == EVariantTypes::Bool && (vTTLA.GetType() == EVariantTypes::Float || vTTLA.GetType() == EVariantTypes::Double))
				{
					cs.bOverride = vEnabled.GetValue<bool>();
					cs.TimeToLookAhead = vTTLA.GetType() == EVariantTypes::Float ? (double)vTTLA.GetValue<float>() : vTTLA.GetValue<double>();
				}
			}
		}
		return cs;
	}

	/**
	 * Check if we have a sample available for the desired time, either in the sample queue or already enqueued in video sink.
	 */
	bool IsVideoSampleAvailableForTime(const TSharedRef<FMediaPlayerFacade>& InMediaPlayerFacade, const FTimespan& InTime)
	{
		// Todo: For Protron, this doesn't work on loops. Only works for preroll.
		// Preroll is caught by the first test. But doesn't work on loops.
		// For loops, the QueryCacheState should catch it, but Protron never has any "loaded" samples.
		
		// Check LastVideoSampleProcessedTimeRange to see if the sample has already been consumed.
		const TRange<FMediaTimeStamp> LastVideoSampleTimeRange = InMediaPlayerFacade->GetLastProcessedVideoSampleTimeRange();
		if (!LastVideoSampleTimeRange.IsEmpty())
		{
			// Remark: ignoring sequence and loop indices for now.
			const TRange<FTimespan> TimeRange(LastVideoSampleTimeRange.GetLowerBoundValue().Time, LastVideoSampleTimeRange.GetUpperBoundValue().Time);
			if (TimeRange.Contains(InTime))
			{
				return true;
			}
		}

		// Query the cache state.
		TRangeSet<FTimespan> CacheRangeSet;
		InMediaPlayerFacade->QueryCacheState(EMediaTrackType::Video, EMediaCacheState::Loaded, CacheRangeSet);
		return CacheRangeSet.Contains(InTime);
	}

	/**
	 * Checks if the player needs to seek to specified time.
	 */
	bool ShouldSeekForTime(const UMediaPlayer* InMediaPlayer, const FTimespan& InTime)
	{
		const TSharedRef<FMediaPlayerFacade> MediaPlayerFacade = InMediaPlayer->GetPlayerFacade();

		// Check if already seeking to desired target.
		const FMediaTimeStamp SeekTarget = MediaPlayerFacade->GetSeekTarget();
		if (SeekTarget.IsValid() && SeekTarget.Time == InTime)
		{
			return false;	// Don't need to seek if already seeking to that specified time.
		}

		// Otherwise, check if we have a sample available for the desired time, either in the sample queue or already processed.
		return IsVideoSampleAvailableForTime(MediaPlayerFacade, InTime);
	}
}

/** Base struct for execution tokens. */
struct FMediaSectionBaseExecutionToken
	: IMovieSceneExecutionToken
{
	FMediaSectionBaseExecutionToken(UMediaSource* InMediaSource, const FMediaSectionBaseMediaSourceOptions& InMediaSourceOptions, const FMovieSceneObjectBindingID& InMediaSourceProxy, int32 InMediaSourceProxyIndex)
		: BaseMediaSource(InMediaSource)
		, MediaSourceProxy(InMediaSourceProxy)
		, MediaSourceProxyIndex(InMediaSourceProxyIndex)
		, BaseMediaSourceOptions(InMediaSourceOptions)
	{
	}

	/**
	 * Gets the media source from either the proxy binding or the media source.
	 */
	UMediaSource* GetMediaSource(IMovieScenePlayer& Player, FMovieSceneSequenceID SequenceID) const
	{
		return UMovieSceneMediaSection::GetMediaSourceOrProxy(Player, SequenceID,
			BaseMediaSource, MediaSourceProxy, MediaSourceProxyIndex);
	}

	/**
	 * Returns the index to identify the media source we are using in the proxy.
	 */
	int32 GetMediaSourceProxyIndex() const { return MediaSourceProxyIndex; }

	/**
	 * Tests if we have a media source proxy.
	 */
	bool IsMediaSourceProxyValid() const { return MediaSourceProxy.IsValid(); }

	/**
	 * Gets the media source options
	 */
	const FMediaSectionBaseMediaSourceOptions& GetBaseMediaSourceOptions() const { return BaseMediaSourceOptions; }

private:
	UMediaSource* BaseMediaSource;
	FMovieSceneObjectBindingID MediaSourceProxy;
	int32 MediaSourceProxyIndex = 0;
	FMediaSectionBaseMediaSourceOptions BaseMediaSourceOptions;
};

struct FMediaSectionPreRollExecutionToken
	: FMediaSectionBaseExecutionToken
{
	FMediaSectionPreRollExecutionToken(UMediaSource* InMediaSource, const FMediaSectionBaseMediaSourceOptions& InMediaSourceOptions, FMovieSceneObjectBindingID InMediaSourceProxy, int32 InMediaSourceProxyIndex, FTimespan InStartTimeSeconds)
		: FMediaSectionBaseExecutionToken(InMediaSource, InMediaSourceOptions, InMediaSourceProxy, InMediaSourceProxyIndex)
		, StartTime(InStartTimeSeconds)
	{ }

	virtual void Execute(const FMovieSceneContext& Context, const FMovieSceneEvaluationOperand& Operand, FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) override
	{
		using namespace PropertyTemplate;

		FMovieSceneMediaData& SectionData = PersistentData.GetSectionData<FMovieSceneMediaData>();
		UMediaPlayer* MediaPlayer = SectionData.GetMediaPlayer();
		const IMediaPlayerProxyInterface* PlayerProxyInterface = Cast<IMediaPlayerProxyInterface>(SectionData.GetPlayerProxy());
		UMediaSource* MediaSource = GetMediaSource(Player, Operand.SequenceID);

		if (MediaPlayer == nullptr || MediaSource == nullptr)
		{
			return;
		}

		// open the media source if necessary
		if (MediaPlayer->GetUrl() != MediaSource->GetUrl())
		{
			SectionData.SeekOnOpen(StartTime);

			FMediaPlayerOptions Options;
			Options.SetAllAsOptional();
			Options.InternalCustomOptions.Emplace(MediaPlayerOptionValues::Environment(), MediaPlayerOptionValues::Environment_Sequencer());
			if (PlayerProxyInterface != nullptr)
			{
				// Set cache settings.
				const FMediaSourceCacheSettings& CacheSettings = PlayerProxyInterface->GetCacheSettings();
				Options.InternalCustomOptions.Emplace(MediaPlayerOptionValues::ImgMediaSmartCacheEnabled(), FVariant(CacheSettings.bOverride));
				Options.InternalCustomOptions.Emplace(MediaPlayerOptionValues::ImgMediaSmartCacheTimeToLookAhead(), FVariant(CacheSettings.TimeToLookAhead));
			}

			MediaPlayer->OpenSourceWithOptions(MediaSource, Options);
			return;
		}

		const bool bMoveToNewTime = Context.GetStatus() != EMovieScenePlayerStatus::Playing || (Context.GetStatus() == EMovieScenePlayerStatus::Playing && Context.HasJumped());
		if (bMoveToNewTime)
		{
			MediaPlayer->SetRate(0.0f);
			MediaPlayer->Seek(StartTime);
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>::Empty());
		}
	}

private:

	FTimespan StartTime;
};


struct FMediaSectionExecutionToken
	: FMediaSectionBaseExecutionToken
{
	FMediaSectionExecutionToken(UMediaSource* InMediaSource, const FMediaSectionBaseMediaSourceOptions& InMediaSourceOptions, FMovieSceneObjectBindingID InMediaSourceProxy, int32 InMediaSourceProxyIndex, float InProxyTextureBlend, bool bInCanPlayerBeOpen, FTimespan InCurrentTime, FTimespan InFrameDuration)
		: FMediaSectionBaseExecutionToken(InMediaSource, InMediaSourceOptions, InMediaSourceProxy, InMediaSourceProxyIndex)
		, CurrentTime(InCurrentTime)
		, FrameDuration(InFrameDuration)
		, PlaybackRate(1.0f)
		, ProxyTextureBlend(InProxyTextureBlend)
		, bCanPlayerBeOpen(bInCanPlayerBeOpen)
	{ }

	static void SeekPlayer(const FMovieSceneContext& InContext, UMediaPlayer* InMediaPlayer, const FTimespan& InMediaTime)
	{
		if (InContext.GetStatus() == EMovieScenePlayerStatus::Scrubbing || InContext.GetStatus() == EMovieScenePlayerStatus::Stopped)
		{
			InMediaPlayer->Scrub(InMediaTime);
		}
		else
		{
			InMediaPlayer->Seek(InMediaTime);
		}
	}

	virtual void Execute(const FMovieSceneContext& Context, const FMovieSceneEvaluationOperand& Operand, FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) override
	{
		FMovieSceneMediaData& SectionData = PersistentData.GetSectionData<FMovieSceneMediaData>();
		UMediaPlayer* MediaPlayer = SectionData.GetMediaPlayer();
		UObject* PlayerProxy = SectionData.GetPlayerProxy();
		UMediaSource* MediaSource = GetMediaSource(Player, Operand.SequenceID);

		if (MediaPlayer == nullptr || MediaSource == nullptr)
		{
			return;
		}

		// Do we have a player proxy?
		IMediaPlayerProxyInterface* PlayerProxyInterface = Cast<IMediaPlayerProxyInterface>(PlayerProxy);
		if (PlayerProxyInterface != nullptr)
		{
			PlayerProxyInterface->ProxySetTextureBlend(SectionData.GetProxyLayerIndex(), SectionData.GetProxyTextureIndex(), ProxyTextureBlend);
			// Can we control the player?
			if (PlayerProxyInterface->IsExternalControlAllowed() == false)
			{
				return;
			}

			if (SectionData.bIsAspectRatioSet == false)
			{
				if (PlayerProxyInterface->ProxySetAspectRatio(MediaPlayer))
				{
					SectionData.bIsAspectRatioSet = true;
				}
			}
		}

		// Can we be open?
		if (bCanPlayerBeOpen == false)
		{
			if (MediaPlayer->IsClosed() == false)
			{
				MediaPlayer->Close();
			}
			return;
		}


		// Check if the cache options have changed mid playback.
		//const FMediaSourceCacheSettings CurrentCacheSettings = GetBaseMediaSourceOptions().CacheSettings;
		const FMediaSourceCacheSettings CurrentCacheSettings = FMediaSectionBaseMediaUtils::GetCurrentCacheSettingsFromPlayer(MediaPlayer);
		const bool bCacheSettingsChanged = PlayerProxyInterface ? CurrentCacheSettings != PlayerProxyInterface->GetCacheSettings() : false;

		// open the media source if necessary
		if (MediaPlayer->GetUrl() != MediaSource->GetUrl() || bCacheSettingsChanged)
		{
			SectionData.SeekOnOpen(CurrentTime);

			FMediaPlayerOptions Options;
			Options.SetAllAsOptional();
			Options.InternalCustomOptions.Emplace(MediaPlayerOptionValues::Environment(), MediaPlayerOptionValues::Environment_Sequencer());
			if (PlayerProxyInterface != nullptr)
			{
				const FMediaSourceCacheSettings& CacheSettings = PlayerProxyInterface->GetCacheSettings();
				Options.InternalCustomOptions.Emplace(MediaPlayerOptionValues::ImgMediaSmartCacheEnabled(), FVariant(CacheSettings.bOverride));
				Options.InternalCustomOptions.Emplace(MediaPlayerOptionValues::ImgMediaSmartCacheTimeToLookAhead(), FVariant(CacheSettings.TimeToLookAhead));
			}

			// Setup an initial blocking range - MediaFramework will block (even through the opening process) in its next tick...
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>(CurrentTime, CurrentTime + FrameDuration));
			MediaPlayer->OpenSourceWithOptions(MediaSource, Options);
			return;
		}

		// seek on open if necessary
		// (usually should not be needed as the blocking on open should ensure we never see the player preparing here)
		if (MediaPlayer->IsPreparing())
		{
			SectionData.SeekOnOpen(CurrentTime);
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>(CurrentTime, CurrentTime + FrameDuration));

			return;
		}

		const FTimespan MediaDuration = MediaPlayer->GetDuration();

		if (MediaDuration.IsZero())
		{
			return; // media has no length
		}

		//
		// update media player
		//

		// Setup media time (used for seeks)
		FTimespan MediaTime = CurrentTime;

		#if MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION
			GLog->Logf(ELogVerbosity::Log, TEXT("Executing time %s, MediaTime %s"), *CurrentTime.ToString(TEXT("%h:%m:%s.%t")), *MediaTime.ToString(TEXT("%h:%m:%s.%t")));
		#endif

		if (Context.GetStatus() == EMovieScenePlayerStatus::Playing)
		{
			if (!MediaPlayer->IsPlaying())
			{
				// If the player has pre-rolled, it is ready and doesn't need to seek.
				if (!FMediaSectionBaseMediaUtils::ShouldSeekForTime(MediaPlayer, MediaTime))
				{
					SeekPlayer(Context, MediaPlayer, MediaTime);
				}

				// Set rate
				// (note that the DIRECTION is important, but the magnitude is not - as we use blocked playback, the range setup to block on will serve as external clock to the player,
				//  the direction is taken into account as hint for internal operation of the player)
				if (!MediaPlayer->SetRate((Context.GetDirection() == EPlayDirection::Forwards) ? 1.0f : -1.0f))
				{
					// Failed to set needed rate. Keep things blocked, as this means the player will still not be playing, this will
					// trigger a seek to each and every frame. A potentially very SLOW method of approximating backwards playback, but better
					// than nothing.
					// -> nothing to do
				}
			}
			else
			{
				// Todo: avoid seek on loop. Causes loop index to be different between player and facade.
				if (Context.HasJumped()) // && !FMediaSectionBaseMediaUtils::ShouldSeekForTime(MediaPlayer, MediaTime))
				{
					SeekPlayer(Context, MediaPlayer, MediaTime);
				}

				const float CurrentPlayerRate = MediaPlayer->GetRate();
				if (Context.GetDirection() == EPlayDirection::Forwards && CurrentPlayerRate < 0.0f)
				{
					if (!MediaPlayer->SetRate(1.0f))
					{
						// Failed to set needed rate. Keep things blocked, as this means the player will still be returning the old rate, we will get here repeatedly
						// and each time trigger a seek. A potentially very SLOW method of approximating backwards playback, but better
						// than nothing.
						SeekPlayer(Context, MediaPlayer, MediaTime);
					}
				}
				else if (Context.GetDirection() == EPlayDirection::Backwards && CurrentPlayerRate > 0.0f)
				{
					if (!MediaPlayer->SetRate(-1.0f))
					{
						// Failed to set needed rate. Keep things blocked, as this means the player will still be returning the old rate, we will get here repeatedly
						// and each time trigger a seek. A potentially very SLOW method of approximating backwards playback, but better
						// than nothing.
						SeekPlayer(Context, MediaPlayer, MediaTime);
					}
				}
			}
		}
		else
		{
			if (MediaPlayer->IsPlaying())
			{
				MediaPlayer->SetRate(0.0f);
			}

			SeekPlayer(Context, MediaPlayer, MediaTime);
		}

		if ((Context.GetStatus() == EMovieScenePlayerStatus::Scrubbing || Context.GetStatus() == EMovieScenePlayerStatus::Stopped)
			&& CVarBlockOnFetchScrub.GetValueOnGameThread() == false)
		{
			// When scrubbing, seek requests are non-blocking.
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>::Empty());
		}
		else
		{
			// Set blocking range / time-range to display
			// (we always use the full current time for this, any adjustments to player timestamps are done internally)
			MediaPlayer->SetBlockOnTimeRange(TRange<FTimespan>(CurrentTime, CurrentTime + FrameDuration));
		}
	}

private:

	FTimespan CurrentTime;
	FTimespan FrameDuration;
	float PlaybackRate;
	float ProxyTextureBlend;
	bool bCanPlayerBeOpen;
};


/* FMovieSceneMediaSectionTemplate structors
 *****************************************************************************/

FMovieSceneMediaSectionTemplate::FMovieSceneMediaSectionTemplate(const UMovieSceneMediaSection& InSection, const UMovieSceneMediaTrack& InTrack)
	: MediaSection(&InSection)
{
	Params.MediaSource = InSection.GetMediaSource();
	Params.MediaSourceProxy = InSection.GetMediaSourceProxy();
	Params.MediaSourceProxyIndex = InSection.MediaSourceProxyIndex;
	Params.MediaSoundComponent = InSection.MediaSoundComponent;
	Params.bLooping = InSection.bLooping;
	Params.StartFrameOffset = InSection.StartFrameOffset;
	Params.CacheSettings = InSection.CacheSettings;

	// If using an external media player link it here so we don't automatically create it later.
	Params.MediaPlayer = InSection.bUseExternalMediaPlayer ? InSection.ExternalMediaPlayer : nullptr;
	Params.MediaTexture = InSection.bUseExternalMediaPlayer ? nullptr : InSection.MediaTexture;

	if (InSection.HasStartFrame())
	{
		Params.SectionStartFrame = InSection.GetRange().GetLowerBoundValue();
	}
	if (InSection.HasEndFrame())
	{
		Params.SectionEndFrame = InSection.GetRange().GetUpperBoundValue();
	}
}


/* FMovieSceneEvalTemplate interface
 *****************************************************************************/

void FMovieSceneMediaSectionTemplate::Evaluate(const FMovieSceneEvaluationOperand& Operand, const FMovieSceneContext& Context, const FPersistentEvaluationData& PersistentData, FMovieSceneExecutionTokens& ExecutionTokens) const
{
	UMediaSource* MediaSource = Params.MediaSource;
	if (((MediaSource == nullptr) && (Params.MediaSourceProxy.IsValid() == false)) || Context.IsPostRoll())
	{
		return;
	}

	// @todo: account for video time dilation if/when these are added

	if (Context.IsPreRoll())
	{
		const FFrameRate FrameRate = Context.GetFrameRate();
		const FFrameNumber StartFrame = Context.HasPreRollEndTime() ? Context.GetPreRollEndFrame() - Params.SectionStartFrame + Params.StartFrameOffset : Params.StartFrameOffset;

		const double StartFrameInSeconds = FrameRate.AsSeconds(StartFrame);
		const int64 StartTicks = static_cast<int64>(StartFrameInSeconds * ETimespan::TicksPerSecond);

		FMediaSectionBaseMediaSourceOptions Options;
		Options.CacheSettings = Params.CacheSettings;
		ExecutionTokens.Add(FMediaSectionPreRollExecutionToken(MediaSource, Options, Params.MediaSourceProxy, Params.MediaSourceProxyIndex, FTimespan(StartTicks)));
	}
	else if (!Context.IsPostRoll() && (Context.GetTime().FrameNumber < Params.SectionEndFrame))
	{
		const FFrameRate FrameRate = Context.GetFrameRate();
		const FFrameTime FrameTime(Context.GetTime().FrameNumber - Params.SectionStartFrame + Params.StartFrameOffset);

		const double FrameTimeInSeconds = FrameRate.AsSeconds(FrameTime);
		const int64 FrameTicks = static_cast<int64>(FrameTimeInSeconds * ETimespan::TicksPerSecond);

		// With zero-length frames (which can occur occasionally), we use the fixed frame time, matching previous behavior.
		const double FrameDurationInSeconds = FMath::Max(FrameRate.AsSeconds(FFrameTime(1)), (Context.GetRange().Size<FFrameTime>()) / Context.GetFrameRate());
		const int64 FrameDurationTicks = static_cast<int64>(FrameDurationInSeconds * ETimespan::TicksPerSecond);

		float ProxyTextureBlend = MediaSection->EvaluateEasing(Context.GetTime());
		bool bCanPlayerBeOpen = true;
		MediaSection->ChannelCanPlayerBeOpen.Evaluate(Context.GetTime(), bCanPlayerBeOpen);

		#if MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION
			GLog->Logf(ELogVerbosity::Log, TEXT("Evaluating frame %i+%f, FrameRate %i/%i, FrameTicks %d, FrameDurationTicks %d"),
				Context.GetTime().GetFrame().Value,
				Context.GetTime().GetSubFrame(),
				FrameRate.Numerator,
				FrameRate.Denominator,
				FrameTicks,
				FrameDurationTicks
			);
		#endif

		FMediaSectionBaseMediaSourceOptions Options;
		Options.CacheSettings = Params.CacheSettings;
		ExecutionTokens.Add(FMediaSectionExecutionToken(MediaSource, Options, Params.MediaSourceProxy, Params.MediaSourceProxyIndex, ProxyTextureBlend, bCanPlayerBeOpen, FTimespan(FrameTicks), FTimespan(FrameDurationTicks)));
	}
}


UScriptStruct& FMovieSceneMediaSectionTemplate::GetScriptStructImpl() const
{
	return *StaticStruct();
}


void FMovieSceneMediaSectionTemplate::Initialize(const FMovieSceneEvaluationOperand& Operand, const FMovieSceneContext& Context, FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) const
{
	FMovieSceneMediaData* SectionData = PersistentData.FindSectionData<FMovieSceneMediaData>();
	if (SectionData == nullptr)
	{
		int32 ProxyTextureIndex = 0;
		int32 ProxyLayerIndex = 0;
		if (MediaSection != nullptr)
		{
			ProxyTextureIndex = MediaSection->TextureIndex;
			ProxyLayerIndex = MediaSection->GetRowIndex();
		}

		// Are we overriding the media player?
		UMediaPlayer* MediaPlayer = Params.MediaPlayer;
		UObject* PlayerProxy = nullptr;
		if (MediaPlayer == nullptr)
		{
			// Nope... do we have an object binding?
			if (Operand.ObjectBindingID.IsValid())
			{
				// Yes. Get the media player from the object.
				IMediaAssetsModule* MediaAssetsModule = FModuleManager::LoadModulePtr<IMediaAssetsModule>("MediaAssets");
				if (MediaAssetsModule != nullptr)
				{
					for (TWeakObjectPtr<> WeakObject : Player.FindBoundObjects(Operand))
					{
						UObject* BoundObject = WeakObject.Get();
						if (BoundObject != nullptr)
						{
							MediaAssetsModule->GetPlayerFromObject(BoundObject, PlayerProxy);
							break;
						}
					}
				}
			}
		}

		// Add section data.
		SectionData = &PersistentData.AddSectionData<FMovieSceneMediaData>();
		const TSharedPtr<FMovieSceneMediaPlayerStore> MediaPlayerStore = FMovieSceneMediaPlayerStoreContainer::GetOrAdd(PersistentData).GetMediaPlayerStore();
		SectionData->Setup(MediaPlayerStore, MediaSection, MediaPlayer, PlayerProxy, ProxyLayerIndex, ProxyTextureIndex);
	}

	if (!ensure(SectionData != nullptr))
	{
		return;
	}

	UMediaPlayer* MediaPlayer = SectionData->GetMediaPlayer();

	if (MediaPlayer == nullptr)
	{
		return;
	}

	const bool IsEvaluating = !(Context.IsPreRoll() || Context.IsPostRoll() || (Context.GetTime().FrameNumber >= Params.SectionEndFrame));
	SectionData->Initialize(IsEvaluating);

	if (Params.MediaSoundComponent != nullptr)
	{
		if (IsEvaluating)
		{
			#if MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION
				GLog->Logf(ELogVerbosity::Log, TEXT("Setting media player %p on media sound component %p"), MediaPlayer, Params.MediaSoundComponent.Get());
			#endif

			Params.MediaSoundComponent->SetMediaPlayer(MediaPlayer);
		}
		else if (Params.MediaSoundComponent->GetMediaPlayer() == MediaPlayer)
		{
			#if MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION
				GLog->Logf(ELogVerbosity::Log, TEXT("Resetting media player on media sound component %p"), Params.MediaSoundComponent.Get());
			#endif

			Params.MediaSoundComponent->SetMediaPlayer(nullptr);
		}
	}

	if (Params.MediaTexture != nullptr)
	{
		if (IsEvaluating)
		{
			#if MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION
				GLog->Logf(ELogVerbosity::Log, TEXT("Setting media player %p on media texture %p"), MediaPlayer, Params.MediaTexture.Get());
			#endif

			Params.MediaTexture->SetMediaPlayer(MediaPlayer);
		}
		else if (Params.MediaTexture->GetMediaPlayer() == MediaPlayer)
		{
			#if MOVIESCENEMEDIATEMPLATE_TRACE_EVALUATION
				GLog->Logf(ELogVerbosity::Log, TEXT("Resetting media player on media texture %p"), Params.MediaTexture.Get());
			#endif

			Params.MediaTexture->SetMediaPlayer(nullptr);
		}
	}

	MediaPlayer->SetLooping(Params.bLooping);
}


void FMovieSceneMediaSectionTemplate::SetupOverrides()
{
	EnableOverrides(RequiresInitializeFlag | RequiresTearDownFlag);
}


void FMovieSceneMediaSectionTemplate::TearDown(FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) const
{
	FMovieSceneMediaData* SectionData = PersistentData.FindSectionData<FMovieSceneMediaData>();

	if (!ensure(SectionData != nullptr))
	{
		return;
	}

	UMediaPlayer* MediaPlayer = SectionData->GetMediaPlayer();

	if (MediaPlayer == nullptr)
	{
		return;
	}

	if ((Params.MediaSoundComponent != nullptr) && (Params.MediaSoundComponent->GetMediaPlayer() == MediaPlayer))
	{
		Params.MediaSoundComponent->SetMediaPlayer(nullptr);
	}

	if ((Params.MediaTexture != nullptr) && (Params.MediaTexture->GetMediaPlayer() == MediaPlayer))
	{
		Params.MediaTexture->SetMediaPlayer(nullptr);
	}

	UObject* PlayerProxy = SectionData->GetPlayerProxy();
	if (PlayerProxy != nullptr)
	{
		IMediaPlayerProxyInterface* PlayerProxyInterface = Cast<IMediaPlayerProxyInterface>(PlayerProxy);
		if (PlayerProxyInterface != nullptr)
		{
			PlayerProxyInterface->ProxySetTextureBlend(SectionData->GetProxyLayerIndex(), SectionData->GetProxyTextureIndex(), 0.0f);
		}
	}

	SectionData->TearDown();
}

