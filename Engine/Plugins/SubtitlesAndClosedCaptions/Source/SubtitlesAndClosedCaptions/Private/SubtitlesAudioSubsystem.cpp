// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubtitlesAudioSubsystem.h"

#include "ActiveSound.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "Engine/Engine.h"
#include "Logging/StructuredLog.h"
#include "MetasoundGeneratorHandle.h"
#include "MetasoundOutput.h"
#include "MetasoundSource.h"
#include "Sound/DialogueSoundWaveProxy.h"
#include "Sound/SoundNodeDialoguePlayer.h"
#include "Sound/SoundWave.h"
#include "SubtitlesAndClosedCaptionsModule.h"
#include "SubtitlesMetaSoundInterface.h"
#include "Subtitles/SubtitlesAndClosedCaptionsTypes.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubtitlesAudioSubsystem)

void USubtitlesAudioSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	USoundNodeDialoguePlayer::OnDialogueSoundWaveProxyParsed.AddUObject(this, &USubtitlesAudioSubsystem::OnDialogueSoundWaveProxyParsed);
}

void USubtitlesAudioSubsystem::Deinitialize()
{
	USoundNodeDialoguePlayer::OnDialogueSoundWaveProxyParsed.RemoveAll(this);

	// Releasing the handles unhooks every analyzer we attached.
	WatchedMetaSounds.Empty();
	MetaSoundInstancesByPlayOrder.Empty();

	Super::Deinitialize();
}

bool USubtitlesAudioSubsystem::IsHandlingDialogueWaveSubtitleProperty()
{
	static const IConsoleVariable* CVarUseNewSubtitles = IConsoleManager::Get().FindConsoleVariable(TEXT("au.UseNewSubtitles"));
	return CVarUseNewSubtitles && CVarUseNewSubtitles->GetBool();
}

void USubtitlesAudioSubsystem::NotifyActiveSoundStartedPlaying(FActiveSound& ActiveSound)
{
	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		if (ActiveSound.bHandleSubtitles)
		{
			if (const USubtitleReferenceAssetUserData* SubtitleUserData = Cast<USubtitleReferenceAssetUserData>(Sound->GetAssetUserDataOfClass(USubtitleReferenceAssetUserData::StaticClass())))
			{
				for (const FSubtitleAssetData& Subtitle : SubtitleUserData->GetSubtitles())
				{
					const bool bUseDurationProperty = (Subtitle.SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
					FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ Subtitle }, bUseDurationProperty ? ESubtitleTiming::InternallyTimed : ESubtitleTiming::ExternallyTimed);
				}
			}

			// Handle DialogueWaves played directly here.
			// DialogueWaves inside SoundCues are handled via the OnDialogueSoundWaveProxyParsed delegate (see SoundNodeDialoguePlayer::ParseNodes).
			if (IsHandlingDialogueWaveSubtitleProperty())
			{
				const UDialogueSoundWaveProxy* DialogueWave = Cast<UDialogueSoundWaveProxy>(Sound);
				if (IsValid(DialogueWave))
				{
					QueueSubtitleFromDialogueWaveProxy(DialogueWave, ActiveSound);
				}
			}
		}

		TryWatchMetaSound(ActiveSound);
	}
}

void USubtitlesAudioSubsystem::TryWatchMetaSound(const FActiveSound& ActiveSound)
{
	// MetaSounds played from inside a SoundCue are not supported: GetSound() would be the cue, and their wave
	// instance hash is neither zero nor derivable here.
	UMetaSoundSource* Source = Cast<UMetaSoundSource>(ActiveSound.GetSound());
	if (!IsValid(Source) || !Source->IsInterfaceDeclared(SubtitlesMetaSoundInterface::GetVersion()))
	{
		return;
	}

	// Tested after the interface so the log below is limited to MetaSounds that opted in.
	if (!ActiveSound.bHandleSubtitles)
	{
		UE_LOGFMT(LogSubtitlesAndClosedCaptions, Verbose, "MetaSound {Name} declares UE.Subtitles but the sound suppresses subtitles.", Source->GetName());
		return;
	}

	// Must match what FMixerSource::PrepareForInitialization gives the generator. A directly played sound is
	// parsed with a zero wave instance hash, see FActiveSound::UpdateWaveInstances.
	const uint64 InstanceID = Audio::GetTransmitterID(ActiveSound.GetAudioComponentID(), 0, ActiveSound.GetPlayOrder());

	ExecuteOnGameThread(
		TEXT("USubtitlesAudioSubsystem::WatchMetaSoundInstance"),
		[WeakThis = TWeakObjectPtr<USubtitlesAudioSubsystem>(this), WeakSource = TWeakObjectPtr<UMetaSoundSource>(Source),
		InstanceID, PlayOrder = ActiveSound.GetPlayOrder(), Priority = ActiveSound.SubtitlePriority, StartOffset = ActiveSound.RequestedStartTime]()
		{
			if (TStrongObjectPtr<USubtitlesAudioSubsystem> ThisPin = WeakThis.Pin())
			{
				if (UMetaSoundSource* SourcePin = WeakSource.Get())
				{
					ThisPin->WatchMetaSoundInstance(SourcePin, InstanceID, PlayOrder, Priority, StartOffset);
				}
			}
		}
	);
}

void USubtitlesAudioSubsystem::WatchMetaSoundInstance(UMetaSoundSource* Source, uint64 InstanceID, uint32 PlayOrder, float SubtitlePriority, float StartOffset)
{
	check(IsInGameThread());

	if (WatchedMetaSounds.Contains(InstanceID))
	{
		return;
	}

	// Instance-keyed: dialogue is often played without a component, and one component may play many instances.
	TSharedPtr<Metasound::FMetasoundGeneratorHandle> Handle = Metasound::FMetasoundGeneratorHandle::Create(TWeakObjectPtr<UMetaSoundSource>(Source), InstanceID);
	if (!Handle.IsValid())
	{
		const FString SourceName = Source->GetName();
		UE_LOGFMT(LogSubtitlesAndClosedCaptions, Warning, "Couldn't watch subtitle outputs on MetaSound {SourceName}; no generator handle.", SourceName);
		return;
	}

	FWatchedMetaSound& Watched = WatchedMetaSounds.Add(InstanceID);
	Watched.GeneratorHandle = Handle;
	Watched.SubtitlePriority = SubtitlePriority;
	Watched.StartOffset = StartOffset;
	MetaSoundInstancesByPlayOrder.FindOrAdd(PlayOrder).Add(InstanceID);

	// Native delegates because FMetaSoundOutput carries a WaveAsset but Blueprint access covers only core types.
	Handle->WatchOutput(
		SubtitlesMetaSoundInterface::Outputs::SubtitleWave,
		FOnMetasoundOutputValueChangedNative::CreateWeakLambda(this, [this, InstanceID](FName, const FMetaSoundOutput& Output)
		{
			OnSubtitleWaveChanged(InstanceID, Output);
		}));

	Handle->WatchOutput(
		SubtitlesMetaSoundInterface::Outputs::IsSubtitleAudible,
		FOnMetasoundOutputValueChangedNative::CreateWeakLambda(this, [this, InstanceID](FName, const FMetaSoundOutput& Output)
		{
			OnIsSubtitleAudibleChanged(InstanceID, Output);
		}));
}

void USubtitlesAudioSubsystem::OnSubtitleWaveChanged(uint64 InstanceID, const FMetaSoundOutput& Output)
{
	check(IsInGameThread());

	FWatchedMetaSound* Watched = WatchedMetaSounds.Find(InstanceID);
	if (Watched == nullptr)
	{
		return;
	}

	Metasound::FWaveAsset NewWave;
	if (!Output.Get(NewWave))
	{
		UE_LOGFMT(LogSubtitlesAndClosedCaptions, Warning, "\"Subtitle Wave\" output was not a Wave Asset; check what is connected to it.");
		return;
	}

	Watched->SubtitleWave = MoveTemp(NewWave);
	UpdateMetaSoundSubtitles(*Watched);
}

void USubtitlesAudioSubsystem::OnIsSubtitleAudibleChanged(uint64 InstanceID, const FMetaSoundOutput& Output)
{
	check(IsInGameThread());

	FWatchedMetaSound* Watched = WatchedMetaSounds.Find(InstanceID);
	if (Watched == nullptr)
	{
		return;
	}

	bool bNewIsAudible = false;
	if (!Output.Get(bNewIsAudible))
	{
		UE_LOGFMT(LogSubtitlesAndClosedCaptions, Warning, "\"Is Subtitle Audible\" output was not a Bool; check what is connected to it.");
		return;
	}

	Watched->bIsAudible = bNewIsAudible;
	UpdateMetaSoundSubtitles(*Watched);
}

void USubtitlesAudioSubsystem::UpdateMetaSoundSubtitles(FWatchedMetaSound& Watched)
{
	check(IsInGameThread());

	const bool bWantsSubtitle = Watched.bIsAudible && Watched.SubtitleWave.IsSoundWaveValid();

	// Nothing to do unless the wave being shown is changing, so repeated updates cost a pointer compare.
	const bool bAlreadyCorrect = bWantsSubtitle
		? Watched.bHasActiveWave && Watched.ActiveWave == Watched.SubtitleWave
		: !Watched.bHasActiveWave;

	if (bAlreadyCorrect)
	{
		return;
	}

	// Stop whatever was showing, including when swapping straight from one wave to another.
	for (const FSubtitleAssetData& Subtitle : Watched.QueuedSubtitles)
	{
		FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Subtitle);
	}
	Watched.QueuedSubtitles.Reset();
	Watched.ActiveWave = Metasound::FWaveAsset();
	Watched.bHasActiveWave = false;

	if (!bWantsSubtitle)
	{
		return;
	}

	// Recorded even with no subtitle data: the graph reports every wave it plays, most of which have none.
	Watched.ActiveWave = Watched.SubtitleWave;
	Watched.bHasActiveWave = true;
	Watched.QueuedSubtitles = FindSubtitlesForWave(Watched.SubtitleWave);

	for (FSubtitleAssetData& Subtitle : Watched.QueuedSubtitles)
	{
		Subtitle.Priority = Watched.SubtitlePriority;
		Subtitle.StartOffset = Watched.StartOffset;

		// Externally timed unless the asset asks to time itself: the wave ending is what removes it.
		const bool bUseDurationProperty = (Subtitle.SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
		FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(
			FQueueSubtitleParameters{ Subtitle }, bUseDurationProperty ? ESubtitleTiming::InternallyTimed : ESubtitleTiming::ExternallyTimed);
	}
}

TArray<FSubtitleAssetData> USubtitlesAudioSubsystem::FindSubtitlesForWave(const Metasound::FWaveAsset& Wave)
{
	check(IsInGameThread());

	if (GEngine == nullptr || !GEngine->bSubtitlesEnabled || GEngine->bSubtitlesForcedOff)
	{
		return {};
	}

	const TSharedPtr<const FSoundWaveProxy> Proxy = Wave.GetWaveProxy();
	if (!Proxy.IsValid())
	{
		return {};
	}

	// A cached flag on the wave data, so most waves cost nothing beyond this check. The proxy cannot reach
	// the USoundWave itself, hence the lookup below for the ones that do carry subtitles.
	const TSharedRef<const FSoundWaveData> WaveData = Proxy->GetSoundWaveDataRef();
	if (!WaveData->HasSubtitleAssetUserData())
	{
		return {};
	}

	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	const FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(
		FSoftObjectPath(FTopLevelAssetPath(WaveData->GetPackageName(), WaveData->GetFName())));

	// No load: the MetaSound rendering it already has it loaded. Blocking could stall the game thread.
	// Non-const because GetAssetUserDataOfClass is.
	UObject* SoundWaveAsset = AssetData.FastGetAsset(/* bLoad = */ false);
	USoundWave* AsSoundWave = Cast<USoundWave>(SoundWaveAsset);

	if (!IsValid(AsSoundWave))
	{
		return {};
	}

	if (const USubtitleReferenceAssetUserData* SubtitleUserData = Cast<USubtitleReferenceAssetUserData>(AsSoundWave->GetAssetUserDataOfClass(USubtitleReferenceAssetUserData::StaticClass())))
	{
		return SubtitleUserData->GetSubtitles();
	}

	return {};
}

void USubtitlesAudioSubsystem::UnwatchMetaSoundInstancesForPlayOrder(uint32 PlayOrder)
{
	check(IsInGameThread());

	TArray<uint64> InstanceIDs;
	if (!MetaSoundInstancesByPlayOrder.RemoveAndCopyValue(PlayOrder, InstanceIDs))
	{
		return;
	}

	for (const uint64 InstanceID : InstanceIDs)
	{
		FWatchedMetaSound Watched;
		if (!WatchedMetaSounds.RemoveAndCopyValue(InstanceID, Watched))
		{
			continue;
		}

		// The source is going away, so nothing else will report the wave stopping.
		for (const FSubtitleAssetData& Subtitle : Watched.QueuedSubtitles)
		{
			FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Subtitle);
		}
	}
}

void USubtitlesAudioSubsystem::NotifyActiveSoundDeleting(const FActiveSound& ActiveSound)
{
	const uint32 PlayOrder = ActiveSound.GetPlayOrder();

	ExecuteOnGameThread(
		TEXT("USubtitlesAudioSubsystem::UnwatchMetaSoundInstancesForPlayOrder"),
		[WeakThis = TWeakObjectPtr<USubtitlesAudioSubsystem>(this), PlayOrder]()
		{
			if (TStrongObjectPtr<USubtitlesAudioSubsystem> ThisPin = WeakThis.Pin())
			{
				ThisPin->UnwatchMetaSoundInstancesForPlayOrder(PlayOrder);
			}
		}
	);

	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		// While bHandleSubtitles can be changed, it's only set when the sound starts playing (only set in UAudioComponent::PlayInternal() ), so it needs to be checked for both starts and stops.
		if (ActiveSound.bHandleSubtitles)
		{
			if (const USubtitleReferenceAssetUserData* SubtitleUserData = Cast<USubtitleReferenceAssetUserData>(Sound->GetAssetUserDataOfClass(USubtitleReferenceAssetUserData::StaticClass())))
			{
				for (const FSubtitleAssetData& Subtitle : SubtitleUserData->GetSubtitles())
				{
					const bool bUseDurationProperty = (Subtitle.SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
					
					// If using the sound's duration, the subtitles will stop on their own. If not, stop them here.
					if (!bUseDurationProperty)
					{
						FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Subtitle);
					}
				}
			}

			if (IsHandlingDialogueWaveSubtitleProperty())
			{
				const UDialogueSoundWaveProxy* DialogueWave = Cast<UDialogueSoundWaveProxy>(Sound);
				if (IsValid(DialogueWave))
				{
					StopSubtitleFromDialogueWaveProxy(DialogueWave, ActiveSound);
				}
				else if (TArray<FSubtitleAssetData>* Subtitles = QueuedSubtitlesByPlayOrder.Find(PlayOrder))
				{
					for (const FSubtitleAssetData& Subtitle : *Subtitles)
					{
						FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Subtitle);
					}
					QueuedSubtitlesByPlayOrder.Remove(PlayOrder);
				}
			}
		}
	}
}

void USubtitlesAudioSubsystem::OnDialogueSoundWaveProxyParsed(const FActiveSound& ActiveSound, const UDialogueSoundWaveProxy* Proxy)
{
	if (ActiveSound.bHandleSubtitles)
	{
		ExecuteOnGameThread(
			TEXT("USubtitlesAudioSubsystem::QueueSubtitleFromParsedSoundWaveProxy"),

			[WeakThis = TWeakObjectPtr<USubtitlesAudioSubsystem>(this),
			Text = Proxy->GetSubtitleText(), Priority = ActiveSound.SubtitlePriority, Duration = Proxy->GetDuration(),
			StartOffset = ActiveSound.RequestedStartTime, PlayOrder = ActiveSound.GetPlayOrder()]()
			{
				if (TStrongObjectPtr<USubtitlesAudioSubsystem> ThisPin = WeakThis.Pin())
				{
					ThisPin->QueueSubtitleFromParsedSoundWaveProxy(Text, Priority, Duration, StartOffset, PlayOrder);
				}
			}
		);
	}
}

void USubtitlesAudioSubsystem::QueueSubtitleFromParsedSoundWaveProxy(const FText Text, const float Priority, const float Duration, const float StartOffset, const uint32 PlayOrder)
{
	// Called from the audio thread, executed on game thread: fired synchronously from Broadcast inside SoundNodeDialoguePlayer::ParseNodes.
	FSubtitleAssetData SubtitleCue;
	SubtitleCue.Text = Text;
	SubtitleCue.Priority = Priority;
	SubtitleCue.Duration = Duration;
	SubtitleCue.StartOffset = StartOffset;

	QueuedSubtitlesByPlayOrder.FindOrAdd(PlayOrder).Add(SubtitleCue);

	FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ SubtitleCue }, ESubtitleTiming::InternallyTimed);
}

void USubtitlesAudioSubsystem::QueueSubtitleFromDialogueWaveProxy(const UDialogueSoundWaveProxy* DialogueWaveProxy, const FActiveSound& ActiveSound)
{
	check(ActiveSound.bHandleSubtitles); // Function should only be called if the Active Sound actually has subtitles it needs queued.
	FSubtitleAssetData SubtitleCue;
	SubtitleCue.Text = DialogueWaveProxy->GetSubtitleText();
	SubtitleCue.Priority = ActiveSound.SubtitlePriority;
	SubtitleCue.Duration = DialogueWaveProxy->GetDuration();
	SubtitleCue.StartOffset = ActiveSound.RequestedStartTime;

	FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ SubtitleCue }, ESubtitleTiming::InternallyTimed);
}

void USubtitlesAudioSubsystem::StopSubtitleFromDialogueWaveProxy(const UDialogueSoundWaveProxy* DialogueWaveProxy, const FActiveSound& ActiveSound)
{
	check(ActiveSound.bHandleSubtitles); // Function should only be called if the Active Sound actually has subtitles it needs queued.
	FSubtitleAssetData SubtitleCue;
	SubtitleCue.Text = DialogueWaveProxy->GetSubtitleText();
	SubtitleCue.Priority = ActiveSound.SubtitlePriority;
	SubtitleCue.Duration = DialogueWaveProxy->GetDuration();
	SubtitleCue.StartOffset = ActiveSound.RequestedStartTime;

	FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(SubtitleCue);
}
