// Copyright Epic Games, Inc. All Rights Reserved.
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Harmonix.h"
#include "HarmonixMetasound/Components/MetasoundMusicClockDriver.h"
#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Components/MusicTimer.h"
#include "HarmonixMetasound/Components/WallClockMusicClockDriver.h"
#include "HarmonixMetasound/MusicClock/MusicClock.h"
#include "HarmonixMetasound/MusicSource/MetasoundMusicSource.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMidi/MusicTimeSpan.h"
#include "Templates/SharedPointer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicClockComponent)

DEFINE_LOG_CATEGORY(LogMusicClock)

namespace MusicClockComponent
{
	bool bUseNewMusicClock = true;

	FAutoConsoleVariableRef CVarUseNewMusicClock(
		TEXT("hmx.MusicClock.UseNewMusicClock"),
		bUseNewMusicClock,
		TEXT("Drive UMusicClockComponent with the IMusicSource/UMusicClock backend instead of the legacy clock drivers. Read once per component when it connects."),
		ECVF_Default);

	/** The timebases that get their own clock. RawAudioRenderTime shares the AudioRenderTime clock. */
	constexpr ECalibratedMusicTimebase ClockedTimebases[] =
	{
		ECalibratedMusicTimebase::AudioRenderTime,
		ECalibratedMusicTimebase::ExperiencedTime,
		ECalibratedMusicTimebase::VideoRenderTime
	};

	/** How far a timebase sits from the audio renderer, in ms. Negative is behind it. */
	float LatencyFromAudioRenderMs(ECalibratedMusicTimebase Timebase)
	{
		switch (Timebase)
		{
		case ECalibratedMusicTimebase::ExperiencedTime:
			return -FHarmonixModule::GetMeasuredUserExperienceAndReactionToAudioRenderOffsetMs();
		case ECalibratedMusicTimebase::VideoRenderTime:
			return -FHarmonixModule::GetMeasuredVideoToAudioRenderOffsetMs();
		default:
			return 0.0f;
		}
	}

	/**
	 * The offset a clock needs to view a stream that is already in SourceTimebase as TargetTimebase.
	 *
	 * Reproduces both legacy drivers: a source in AudioRenderTime yields 0 / -UserExp / -Video, and a
	 * source in ExperiencedTime yields +UserExp / 0 / UserExp-Video.
	 */
	float CalibrationOffsetMs(ECalibratedMusicTimebase TargetTimebase, ECalibratedMusicTimebase SourceTimebase)
	{
		return LatencyFromAudioRenderMs(TargetTimebase) - LatencyFromAudioRenderMs(SourceTimebase);
	}
}

UMusicClockComponent::UMusicClockComponent()
{
	MakeDefaultSongMap();
	PrimaryComponentTick.bCanEverTick = false;
	bAutoActivate = false;
	MusicTimerManager = CreateDefaultSubobject<UMusicTimerManager>(TEXT("MusicTimerManager_MusicClockComponent"));
}

TNotNull<UMusicClockComponent*> UMusicClockComponent::CreateMusicClockShared(UObject* WorldContextObject, bool bPersistAcrossLevelTransition)
{
	// Mirroring UGameplayStatics::CreateSound2D / FAudioDevice::CreateComponent:
	// - If we have an owning actor, register with them, use them as the Outer
	// - If not, register with the world, use the transient package as the Outer
	// - But if we want to persist through level transitions, don't register at all

	AActor* OwningActor = nullptr;
	UWorld* World = nullptr;
	if (!bPersistAcrossLevelTransition && WorldContextObject)
	{
		OwningActor = Cast<AActor>(WorldContextObject);
		if (!OwningActor)
		{
			OwningActor = WorldContextObject->GetTypedOuter<AActor>();
		}

		World = WorldContextObject->GetWorld();
	}

	UObject* OuterToUse = OwningActor ? OwningActor : GetTransientPackageAsObject();
	TNotNull<UMusicClockComponent*> NewClock = NewObject<UMusicClockComponent>(OuterToUse);

	if (NewClock->GetOwner())
	{
		NewClock->RegisterComponent();
	}
	else if (World)
	{
		NewClock->RegisterComponentWithWorld(World);
	}

	return NewClock;
}

UMusicClockComponent* UMusicClockComponent::CreateMetasoundDrivenMusicClock(UObject* WorldContextObject, UAudioComponent* InAudioComponent, FName MetasoundOutputPinName, bool Start, bool bPersistAcrossLevelTransition)
{
	TNotNull<UMusicClockComponent*> NewClock = CreateMusicClockShared(WorldContextObject, bPersistAcrossLevelTransition);
	NewClock->DriveMethod = EMusicClockDriveMethod::MetaSound;
	NewClock->MetasoundOutputName = MetasoundOutputPinName;
	NewClock->ConnectToMetasoundOnAudioComponent(InAudioComponent);
	if (Start)
	{
		NewClock->Start();
	}
	return NewClock;
}

UMusicClockComponent* UMusicClockComponent::CreateWallClockDrivenMusicClock(UObject* WorldContextObject, UMidiFile* InTempoMap, bool Start, bool bPersistAcrossLevelTransition)
{
	TNotNull<UMusicClockComponent*> NewClock = CreateMusicClockShared(WorldContextObject, bPersistAcrossLevelTransition);
	NewClock->ConnectToWallClockForMidi(InTempoMap);
	if (Start)
	{
		NewClock->Start();
	}
	return NewClock;
}

UMusicClockComponent* UMusicClockComponent::CreateMusicClockWithSettings(UObject* WorldContextObject, TInstancedStruct<FMusicClockSettingsBase> MusicClockSettings, bool Start, bool bPersistAcrossLevelTransition)
{
	TNotNull<UMusicClockComponent*> NewClock = CreateMusicClockShared(WorldContextObject, bPersistAcrossLevelTransition);

	if (const FMetasoundMusicClockSettings* MetasoundClockSettings = MusicClockSettings.GetPtr<FMetasoundMusicClockSettings>())
	{
		NewClock->DriveMethod = EMusicClockDriveMethod::MetaSound;
		NewClock->DefaultTempo = MetasoundClockSettings->DefaultTempo;
		NewClock->DefaultTimeSignatureNum = MetasoundClockSettings->DefaultTimeSigNumerator;
		NewClock->DefaultTimeSignatureDenom = MetasoundClockSettings->DefaultTimeSigDenominator;
		NewClock->MetasoundOutputName = MetasoundClockSettings->MetasoundOutputName;
		NewClock->ConnectToMetasoundOnAudioComponent(MetasoundClockSettings->AudioComponent);
	}
	else if (const FWallClockMusicClockSettings* WallClockSettings = MusicClockSettings.GetPtr<FWallClockMusicClockSettings>())
	{
		NewClock->DriveMethod = EMusicClockDriveMethod::WallClock;
		NewClock->DefaultTempo = WallClockSettings->DefaultTempo;
		NewClock->DefaultTimeSignatureNum = WallClockSettings->DefaultTimeSigNumerator;
		NewClock->DefaultTimeSignatureDenom = WallClockSettings->DefaultTimeSigDenominator;
		NewClock->ConnectToWallClockForMidi(WallClockSettings->TempoMap);
	}
	else
	{
		NewClock->ConnectToCustomClockWithSettings(MusicClockSettings);
	}
	
	if (Start)
	{
		NewClock->Start();
	}
	return NewClock;
}


bool UMusicClockComponent::ConnectToMetasoundOnAudioComponent(UAudioComponent* InAudioComponent)
{
	DriveMethod = EMusicClockDriveMethod::MetaSound;
	MetasoundsAudioComponent = InAudioComponent;

	if (ConnectToMusicSource())
	{
		return true;
	}

	return ConnectToMetasound();
}

void UMusicClockComponent::ConnectToWallClockForMidi(UMidiFile* InTempoMap)
{
	ConnectToWallClockForMidi(InTempoMap, 0.0f);
}

void UMusicClockComponent::ConnectToWallClockForMidi(UMidiFile* InTempoMap, float InStartPositionSeconds)
{
	DriveMethod = EMusicClockDriveMethod::WallClock;
	TempoMap = InTempoMap;
	StartPositionSeconds = InStartPositionSeconds;

	if (ConnectToMusicSource())
	{
		return;
	}

	ConnectToWallClock();
}

void UMusicClockComponent::ConnectToCustomClockWithSettings(TInstancedStruct<FMusicClockSettingsBase> InMusicClockSettings)
{
	DriveMethod = EMusicClockDriveMethod::Custom;
	MusicClockSettings = InMusicClockSettings;

	if (ConnectToMusicSource())
	{
		return;
	}

	ConnectToCustomClock();
}

void UMusicClockComponent::SetDefaultTempo(float TempoBpm)
{
	// Defaults only used to make the tempo map, once before ever running.
	ensure(GetState() == EMusicClockState::Stopped);
	DefaultTempo = TempoBpm;
}

void UMusicClockComponent::SetDefaultTimeSignatureNum(int Num)
{
	ensure(GetState() == EMusicClockState::Stopped);
	DefaultTimeSignatureNum = Num;
}

void UMusicClockComponent::SetDefaultTimeSignatureDenom(int Denom)
{
	ensure(GetState() == EMusicClockState::Stopped);
	DefaultTimeSignatureDenom = Denom;
}

void UMusicClockComponent::UpdateClock()
{
	if (bUsingMusicSourceBackend)
	{
		// Two passes, mirroring the update subsystem: every clock reaches its final position for the
		// frame before any of them broadcasts, so a handler never sees a half-updated set.
		for (TObjectPtr<UMusicClock>& Clock : Clocks)
		{
			if (Clock)
			{
				Clock->UpdateForGameFrame();
			}
		}
		// A copy, since a handler that stops or restarts the clock replaces Clocks. Clocks it
		// detached are skipped.
		const TArray<TObjectPtr<UMusicClock>, TInlineAllocator<(int32)ECalibratedMusicTimebase::Count>> ClocksToBroadcast(Clocks);
		for (UMusicClock* Clock : ClocksToBroadcast)
		{
			if (Clock && Clocks.Contains(Clock))
			{
				Clock->BroadcastEventsForGameFrame();
			}
		}
		return;
	}

	if (ClockDriver)
	{
		ClockDriver->UpdateClockForGameFrame();
		MusicTimerManager->UpdateForGameFrame(ClockDriver->CurrentSongPos);

		BroadcastSongPosChanges(TimebaseForBarAndBeatEvents);
		BroadcastSeekLoopDetections(ECalibratedMusicTimebase::AudioRenderTime);
		BroadcastSeekLoopDetections(ECalibratedMusicTimebase::ExperiencedTime);
		BroadcastSeekLoopDetections(ECalibratedMusicTimebase::VideoRenderTime);
	}
}

void UMusicClockComponent::CreateBackend()
{
	if (ConnectToMusicSource())
	{
		return;
	}

	if (DriveMethod == EMusicClockDriveMethod::WallClock)
	{
		ConnectToWallClock();
	}
	else if (DriveMethod == EMusicClockDriveMethod::MetaSound)
	{
		ConnectToMetasound();
	}
	else if (DriveMethod == EMusicClockDriveMethod::Custom)
	{
		ConnectToCustomClock();
	}

	if (!ClockDriver)
	{
		UE_LOGF(LogMusicClock, Error, "Failed to create clock driver as configured for component '%ls', falling back to wall clock", *GetNameSafe(this));
		ConnectToWallClock();
	}
}

TInstancedStruct<FMusicClockSettingsBase> UMusicClockComponent::MakeEffectiveClockSettings() const
{
	if (DriveMethod == EMusicClockDriveMethod::Custom)
	{
		return MusicClockSettings;
	}

	if (DriveMethod == EMusicClockDriveMethod::MetaSound)
	{
		TInstancedStruct<FMusicClockSettingsBase> Result = TInstancedStruct<FMusicClockSettingsBase>::Make<FMetasoundMusicClockSettings>();
		FMetasoundMusicClockSettings& Settings = Result.GetMutable<FMetasoundMusicClockSettings>();
		Settings.DefaultTempo = DefaultTempo;
		Settings.DefaultTimeSigNumerator = DefaultTimeSignatureNum;
		Settings.DefaultTimeSigDenominator = DefaultTimeSignatureDenom;
		Settings.MetasoundOutputName = MetasoundOutputName;
		Settings.AudioComponent = MetasoundsAudioComponent;
		return Result;
	}

	TInstancedStruct<FMusicClockSettingsBase> Result = TInstancedStruct<FMusicClockSettingsBase>::Make<FWallClockMusicClockSettings>();
	FWallClockMusicClockSettings& Settings = Result.GetMutable<FWallClockMusicClockSettings>();
	Settings.DefaultTempo = DefaultTempo;
	Settings.DefaultTimeSigNumerator = DefaultTimeSignatureNum;
	Settings.DefaultTimeSigDenominator = DefaultTimeSignatureDenom;
	Settings.TempoMap = TempoMap;
	Settings.StartPositionSecs = StartPositionSeconds;
	return Result;
}

bool UMusicClockComponent::ConnectToMusicSource()
{
	DisconnectFromMusicSource();
	bUsingMusicSourceBackend = false;

	if (!MusicClockComponent::bUseNewMusicClock)
	{
		return false;
	}

	const TInstancedStruct<FMusicClockSettingsBase> EffectiveSettings = MakeEffectiveClockSettings();
	const FMusicClockSettingsBase* Settings = EffectiveSettings.GetPtr<FMusicClockSettingsBase>();
	if (!Settings)
	{
		return false;
	}

	// Settings types that have not implemented CreateSource return nothing, which drops this
	// component back to the legacy driver rather than leaving it without a backend.
	MusicSource = Settings->CreateSource(this);
	if (!MusicSource)
	{
		return false;
	}

	DisconnectFromClockDriver();

	// The clocks are not registered with the update subsystem. The component drives them from
	// UpdateClock so everything a caller can observe through the component lands in the same phase
	// of the frame it did on the legacy driver.
	Clocks.SetNum((int32)ECalibratedMusicTimebase::Count);
	for (ECalibratedMusicTimebase Timebase : MusicClockComponent::ClockedTimebases)
	{
		UMusicClock* Clock = NewObject<UMusicClock>(this);
		Clock->SetSource(MusicSource);
		// Offsets are measured from the timebase the source's stream is already in, so they have to
		// be taken against what the source actually emits.
		Clock->SetOffsetMs(MusicClockComponent::CalibrationOffsetMs(Timebase, Settings->SourceStreamTimebase));
		Clocks[(int32)Timebase] = Clock;
	}

	bUsingMusicSourceBackend = true;
	BindMusicSourceEvents();

	// Reconnecting while active replaces a started source, so start the new one.
	if (IsActive())
	{
		MusicSource->Start();
	}
	return true;
}

void UMusicClockComponent::BindMusicSourceEvents()
{
	// Connect/disconnect is a Metasound concept: there is no generator to attach for a wall clock or
	// an anim montage, so this is the one place the component knows a concrete source type.
	if (UMetasoundMusicSource* MetasoundSource = Cast<UMetasoundMusicSource>(MusicSource.GetObject()))
	{
		MetasoundSource->OnConnected.AddWeakLambda(this, [this]() { MusicClockConnectedEvent.Broadcast(); });
		MetasoundSource->OnDisconnected.AddWeakLambda(this, [this]() { MusicClockDisconnectedEvent.Broadcast(); });
	}

	if (UMusicClock* EventClock = GetMusicClock(TimebaseForBarAndBeatEvents))
	{
		EventClock->BeatEvent.AddDynamic(this, &UMusicClockComponent::HandleClockBeat);
		EventClock->BarEvent.AddDynamic(this, &UMusicClockComponent::HandleClockBar);
		EventClock->SectionEvent.AddDynamic(this, &UMusicClockComponent::HandleClockSection);
	}

	if (UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime))
	{
		Clock->MusicTimeDiscontinuityEvent.AddDynamic(this, &UMusicClockComponent::HandleAudioRenderDiscontinuity);
		// Every clock takes its play state from the same source, so one binding covers them all.
		// This is the clock GetState reads.
		Clock->PlayStateEvent.AddDynamic(this, &UMusicClockComponent::HandleClockPlayState);
	}
	if (UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::ExperiencedTime))
	{
		Clock->MusicTimeDiscontinuityEvent.AddDynamic(this, &UMusicClockComponent::HandleExperiencedDiscontinuity);
	}
	if (UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::VideoRenderTime))
	{
		Clock->MusicTimeDiscontinuityEvent.AddDynamic(this, &UMusicClockComponent::HandleVideoRenderDiscontinuity);
	}
}

void UMusicClockComponent::HandleClockBeat(int BeatNumber, int BeatInBar)
{
	BeatEvent.Broadcast(BeatNumber, BeatInBar);
}

void UMusicClockComponent::HandleClockBar(int BarNumber)
{
	BarEvent.Broadcast(BarNumber);
}

void UMusicClockComponent::HandleClockSection(const FString& SectionName, float SectionStartMs, float SectionLengthMs)
{
	SectionEvent.Broadcast(SectionName, SectionStartMs, SectionLengthMs);
}

void UMusicClockComponent::HandleClockPlayState(EMusicClockState State)
{
	PlayStateEvent.Broadcast(State);
}

void UMusicClockComponent::HandleAudioRenderDiscontinuity(EMusicTimeDiscontinuityType Type, const FMidiSongPos& PreviousPos, const FMidiSongPos& NewPos)
{
	AudioRenderMusicTimeDiscontinuityEvent.Broadcast(Type, PreviousPos, NewPos);
}

void UMusicClockComponent::HandleExperiencedDiscontinuity(EMusicTimeDiscontinuityType Type, const FMidiSongPos& PreviousPos, const FMidiSongPos& NewPos)
{
	PlayerExperienceMusicTimeDiscontinuityEvent.Broadcast(Type, PreviousPos, NewPos);
}

void UMusicClockComponent::HandleVideoRenderDiscontinuity(EMusicTimeDiscontinuityType Type, const FMidiSongPos& PreviousPos, const FMidiSongPos& NewPos)
{
	VideoRenderMusicTimeDiscontinuityEvent.Broadcast(Type, PreviousPos, NewPos);
}

void UMusicClockComponent::DisconnectFromMusicSource()
{
	TArray<TObjectPtr<UMusicClock>> OldClocks = MoveTemp(Clocks);

	if (UObject* SourceObject = MusicSource.GetObject())
	{
		if (UMetasoundMusicSource* MetasoundSource = Cast<UMetasoundMusicSource>(SourceObject))
		{
			MetasoundSource->OnConnected.RemoveAll(this);
			MetasoundSource->OnDisconnected.RemoveAll(this);
		}
		UMidiClockUpdateSubsystem::StopTrackingMusicSource(SourceObject);
	}
	MusicSource = TScriptInterface<IMusicSource>();

	// Last, so a listener hearing Stopped sees the component fully disconnected.
	for (UMusicClock* Clock : OldClocks)
	{
		if (Clock)
		{
			Clock->BeatEvent.RemoveAll(this);
			Clock->BarEvent.RemoveAll(this);
			Clock->SectionEvent.RemoveAll(this);
			Clock->MusicTimeDiscontinuityEvent.RemoveAll(this);
			// Reports Stopped through the forwarded PlayStateEvent if the clock was running.
			Clock->SetSource(TScriptInterface<IMusicSource>());
			Clock->PlayStateEvent.RemoveAll(this);
		}
	}
}

UMusicClock* UMusicClockComponent::GetMusicClock(ECalibratedMusicTimebase Timebase) const
{
	// Nothing observes the raw stream through a clock, so deltas and discontinuities asked for on the
	// raw timebase come from the audio render clock. Positions do not: see GetCurrentSongPosInternal.
	if (Timebase == ECalibratedMusicTimebase::RawAudioRenderTime)
	{
		Timebase = ECalibratedMusicTimebase::AudioRenderTime;
	}

	const int32 Index = (int32)Timebase;
	return Clocks.IsValidIndex(Index) ? Clocks[Index].Get() : nullptr;
}

bool UMusicClockComponent::ConnectToMetasound()
{
	check(DriveMethod == EMusicClockDriveMethod::MetaSound);
	if (!::IsValid(MetasoundsAudioComponent))
	{
		return false;
	}
	DisconnectFromClockDriver();
	DisconnectFromMusicSource();
	FMetasoundMusicClockSettings MetasoundClockSettings;
	MetasoundClockSettings.AudioComponent = MetasoundsAudioComponent;
	MetasoundClockSettings.MetasoundOutputName = MetasoundOutputName;
	MetasoundClockSettings.DefaultTempo = DefaultTempo;
	MetasoundClockSettings.DefaultTimeSigNumerator = DefaultTimeSignatureNum;
	MetasoundClockSettings.DefaultTimeSigDenominator = DefaultTimeSignatureDenom;
	TSharedPtr<FMetasoundMusicClockDriver> MetasoundClockDriver = MakeShared<FMetasoundMusicClockDriver>(this, MetasoundClockSettings);
	bool Connected = MetasoundClockDriver->ConnectToAudioComponentsMetasound(
		MetasoundsAudioComponent,
		MetasoundOutputName,
		UMetasoundGeneratorHandle::FOnAttached::FDelegate::CreateLambda([this](){ MusicClockConnectedEvent.Broadcast(); }),
		UMetasoundGeneratorHandle::FOnDetached::FDelegate::CreateLambda([this](){ MusicClockDisconnectedEvent.Broadcast(); }));
	MetasoundClockDriver->RunPastMusicEnd = RunPastMusicEnd;
	ClockDriver = MoveTemp(MetasoundClockDriver);
	if (IsActive())
	{
		ClockDriver->Start();
	}
	return Connected;
}

void UMusicClockComponent::ConnectToWallClock()
{
	// we don't 'check' that the driver mode is wall clock here because if the driver mode is metasound and we can't 
	// connect for some reason we will fall back to this clock driver!
	DisconnectFromClockDriver();
	DisconnectFromMusicSource();
	FWallClockMusicClockSettings WallClockSettings;
	WallClockSettings.TempoMap = TempoMap;
	WallClockSettings.StartPositionSecs = StartPositionSeconds;
	WallClockSettings.DefaultTempo = DefaultTempo;
	WallClockSettings.DefaultTimeSigNumerator = DefaultTimeSignatureNum;
	WallClockSettings.DefaultTimeSigDenominator = DefaultTimeSignatureDenom;
	ClockDriver = MakeShared<FWallClockMusicClockDriver>(this, WallClockSettings);
	if (IsActive())
	{
		ClockDriver->Start();
	}
}

void UMusicClockComponent::ConnectToCustomClock()
{
	check(DriveMethod == EMusicClockDriveMethod::Custom);
	DisconnectFromClockDriver();
	DisconnectFromMusicSource();
	const FMusicClockSettingsBase* Settings = MusicClockSettings.GetPtr<FMusicClockSettingsBase>();
	if (!Settings)
	{
		UE_LOGF(LogMusicClock, Error, "Invalid settings for custom clock driver on component '%ls'", *GetNameSafe(this));
		return;
	}

	ClockDriver = Settings->MakeInstance(this);
	if (!ClockDriver)
	{
		UE_LOGF(LogMusicClock, Error, "Failed to create custom clock driver on component '%ls'", *GetNameSafe(this));
		return;
	}

	if (IsActive())
	{
		ClockDriver->Start();
	}
}

void UMusicClockComponent::DisconnectFromClockDriver()
{
	if (ClockDriver)
	{
		ClockDriver->Disconnect();
		ClockDriver = nullptr;
	}
}

FMidiSongPos UMusicClockComponent::CalculateSongPosWithOffset(float MsOffset, ECalibratedMusicTimebase Timebase) const
{
	FMidiSongPos Result;
	if (bUsingMusicSourceBackend)
	{
		const FMidiSongPos& SongPos = GetCurrentSongPosInternal(Timebase);
		if (SongPos.IsValid())
		{
			Result.SetByTime((SongPos.SecondsIncludingCountIn * 1000.0f) + MsOffset, GetSongMaps());
			return Result;
		}
	}
	else if (ClockDriver)
	{
		if (ClockDriver->CalculateSongPosWithOffset(MsOffset, Timebase, Result))
		{
			return Result;
		}
	}

	// otherwise, use our song maps copy
	Result.SetByTime((GetCurrentSongPosInternal(Timebase).SecondsIncludingCountIn * 1000.0f) + MsOffset, DefaultMaps);
	return Result;
}

const FMidiSongPos& UMusicClockComponent::GetRawUnsmoothedAudioRenderPos() const
{
	static const FMidiSongPos PosZero;

	if (bUsingMusicSourceBackend)
	{
		return GetCurrentSongPosInternal(ECalibratedMusicTimebase::RawAudioRenderTime);
	}

	return ClockDriver ? ClockDriver->GetCurrentRawAudioRenderSongPos() : PosZero;
}

TOptional<double> UMusicClockComponent::GetSongTimeAtPlatformTime(double PlatformTimeSeconds, double OffsetSeconds) const
{
	if (bUsingMusicSourceBackend)
	{
		if (const UMetasoundMusicSource* MetasoundSource = Cast<UMetasoundMusicSource>(MusicSource.GetObject()))
		{
			const TOptional<FMetasoundMusicSourceTime> Time = MetasoundSource->GetSongTimeAtPlatformTime(PlatformTimeSeconds, OffsetSeconds);
			return Time.IsSet() ? TOptional<double>(Time->SongSeconds) : TOptional<double>();
		}
		return {};
	}

	return ClockDriver ? ClockDriver->GetSongTimeAtPlatformTime(PlatformTimeSeconds, OffsetSeconds) : TOptional<double>();
}

void UMusicClockComponent::Activate(bool bReset)
{
	// cache the value of ShouldActivate before calling the super
	bool bShouldActivate = bReset || ShouldActivate();
	Super::Activate(bReset);

	if (!bShouldActivate)
	{
		return;
	}

	// A music source still preparing reports Stopped, but has to be torn down all the same.
	if (bReset && (GetState() != EMusicClockState::Stopped || MusicSource))
	{
		if (bUsingMusicSourceBackend)
		{
			MusicSource->Stop();
			DisconnectFromMusicSource();
		}
		else if (ClockDriver)
		{
			ClockDriver->Stop();
			DisconnectFromClockDriver();
			PlayStateEvent.Broadcast(EMusicClockState::Stopped);
		}
	}

	if (GetState() == EMusicClockState::Running)
	{
		return;
	}

	MakeDefaultSongMap();

	if (!MetasoundsAudioComponent && GetOwner())
	{
		MetasoundsAudioComponent = GetOwner()->FindComponentByClass<UAudioComponent>();
	}

	if (!ClockDriver && !MusicSource)
	{
		CreateBackend();
	}

	if (bUsingMusicSourceBackend)
	{
		if (ensure(MusicSource))
		{
			MusicSource->Start();
			LastBroadcastBeat = -1;
			LastBroadcastBar = -1;
			// The clock broadcasts Running once the source is.
			UMidiClockUpdateSubsystem::TrackMusicClockComponent(this);
		}
		return;
	}

	if (ensure(ClockDriver))
	{
		ClockDriver->Start();
		LastBroadcastBeat = -1;
		LastBroadcastBar = -1;
		UMidiClockUpdateSubsystem::TrackMusicClockComponent(this);
		PlayStateEvent.Broadcast(EMusicClockState::Running);
	}
}

void UMusicClockComponent::Deactivate()
{
	bool bShouldDeactivate = IsActive();
	Super::Deactivate();

	if (!bShouldDeactivate)
	{
		return;
	}

	// A music source still preparing reports Stopped, but has to be torn down all the same.
	if (GetState() == EMusicClockState::Stopped && !MusicSource)
	{
		return;
	}

	if (bUsingMusicSourceBackend)
	{
		if (MusicSource)
		{
			MusicSource->Stop();
		}
	}
	else if (ClockDriver)
	{
		ClockDriver->Stop();
	}
	LastBroadcastBeat = -1;
	LastBroadcastBar  = -1;
	UMidiClockUpdateSubsystem::StopTrackingMusicClockComponent(this);
	DisconnectFromClockDriver();
	DisconnectFromMusicSource();
	if (!bUsingMusicSourceBackend)
	{
		PlayStateEvent.Broadcast(EMusicClockState::Stopped);
	}
}

void UMusicClockComponent::BeginPlay()
{
	Super::BeginPlay();
}

void UMusicClockComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
	UMidiClockUpdateSubsystem::StopTrackingMusicClockComponent(this);
	DisconnectFromClockDriver();
	DisconnectFromMusicSource();
}

void UMusicClockComponent::BeginDestroy()
{
	Super::BeginDestroy();
	// Too late to tell anyone it stopped.
	PlayStateEvent.Clear();
	UMidiClockUpdateSubsystem::StopTrackingMusicClockComponent(this);
	DisconnectFromClockDriver();
	DisconnectFromMusicSource();
}

void UMusicClockComponent::SetTempoMapForWallClock(UMidiFile* InTempoMap)
{
	ensure(GetState() == EMusicClockState::Stopped);
	TempoMap = InTempoMap;
	if (ClockDriver)
	{
		UE_LOGF(LogMusicClock, Log, "Tempo Maps have changed! Clock requires restart");
	}
}

void UMusicClockComponent::SetRunPastMusicEnd(bool bRunPastMusicEnd)
{
	RunPastMusicEnd = bRunPastMusicEnd;

	if (bUsingMusicSourceBackend)
	{
		// Deprecated on this backend. The stored value is still reported by GetRunPastMusicEnd so
		// readers keep working, but nothing acts on it: a source that outlives its content should be
		// its own IMusicSource rather than a flag on the one that does not.
		UE_CLOGF(bRunPastMusicEnd, LogMusicClock, Warning,
			"RunPastMusicEnd has no effect on the music source backend; component '%ls' will stop at the end of its music.",
			*GetNameSafe(this));
		return;
	}

	if (DriveMethod == EMusicClockDriveMethod::MetaSound)
	{
		if (TSharedPtr<FMetasoundMusicClockDriver> MetasoundClockDriver = StaticCastSharedPtr<FMetasoundMusicClockDriver>(ClockDriver))
		{
			MetasoundClockDriver->RunPastMusicEnd = bRunPastMusicEnd;
		}
	}
}

bool UMusicClockComponent::GetRunPastMusicEnd() const
{
	if (!bUsingMusicSourceBackend && DriveMethod == EMusicClockDriveMethod::MetaSound)
	{
		if (TSharedPtr<FMetasoundMusicClockDriver> MetasoundClockDriver = StaticCastSharedPtr<FMetasoundMusicClockDriver>(ClockDriver))
		{
			return MetasoundClockDriver->RunPastMusicEnd;
		}
	}
	return RunPastMusicEnd;
}

float UMusicClockComponent::GetCurrentTempo() const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime);
		return Clock ? Clock->GetCurrentTempo() : 0.0f;
	}

	if (ClockDriver)
	{
		return ClockDriver->Tempo;
	}
	return 0.0f;
}

float UMusicClockComponent::GetCurrentBeatsPerMinute() const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime);
		return Clock ? Clock->GetCurrentBeatsPerMinute() : 0.0f;
	}

	if (ClockDriver)
	{
		return ClockDriver->GetBeatsPerMinute();
	}
	return 0.0f;
}

void UMusicClockComponent::GetCurrentTimeSignature(int& OutNumerator, int& OutDenominator) const
{
	OutNumerator = 0;
	OutDenominator = 0;

	if (bUsingMusicSourceBackend)
	{
		if (const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime))
		{
			Clock->GetCurrentTimeSignature(OutNumerator, OutDenominator);
		}
		return;
	}

	if (ClockDriver)
	{
		OutNumerator = ClockDriver->TimeSignatureNum;
		OutDenominator = ClockDriver->TimeSignatureDenom;
	}
}

FTimeSignature UMusicClockComponent::GetCurrentTimeSignatureStruct() const
{
	int Numerator = 0;
	int Denominator = 0;
	GetCurrentTimeSignature(Numerator, Denominator);
	return FTimeSignature(Numerator, Denominator);
}

float UMusicClockComponent::GetCurrentBarsPerSecond() const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime);
		return Clock ? Clock->GetCurrentBarsPerSecond() : 0.0f;
	}

	if (ClockDriver)
	{
		return ClockDriver->CurrentBarsPerSecond;
	}
	return 0;
}

float UMusicClockComponent::GetCurrentSecondsPerBar() const
{
	const float BarsPerSecond = GetCurrentBarsPerSecond();
	return (BarsPerSecond != 0) ? (1.0f / BarsPerSecond) : 0;
}

float UMusicClockComponent::GetCurrentBeatsPerSecond() const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime);
		return Clock ? Clock->GetCurrentBeatsPerSecond() : 0.0f;
	}

	if (ClockDriver)
	{
		return ClockDriver->CurrentBeatsPerSecond;
	}
	return 0;
}

float UMusicClockComponent::GetCurrentSecondsPerBeat() const
{
	const float BeatsPerSecond = GetCurrentBeatsPerSecond();
	return (BeatsPerSecond != 0) ? (1.0f / BeatsPerSecond) : 0;
}

float UMusicClockComponent::GetCurrentClockAdvanceRate() const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime);
		return Clock ? Clock->GetCurrentClockAdvanceRate() : 0.0f;
	}

	if (ClockDriver)
	{
		return ClockDriver->CurrentClockAdvanceRate;
	}
	return 0.0f;
}

void UMusicClockComponent::Start()
{
	Activate(false);
}

void UMusicClockComponent::Pause()
{
	if (GetState() != EMusicClockState::Running)
	{
		return;
	}

	if (bUsingMusicSourceBackend)
	{
		// The clock broadcasts Paused once the source is.
		MusicSource->Pause();
		return;
	}

	ClockDriver->Pause();
	PlayStateEvent.Broadcast(EMusicClockState::Paused);
}

void UMusicClockComponent::Continue()
{
	if (GetState() != EMusicClockState::Paused)
	{
		return;
	}

	if (bUsingMusicSourceBackend)
	{
		// The clock broadcasts Running once the source is.
		MusicSource->Continue();
		return;
	}

	ClockDriver->Continue();
	PlayStateEvent.Broadcast(EMusicClockState::Running);
}

void UMusicClockComponent::Stop()
{
	Deactivate();
}

EMusicClockState UMusicClockComponent::GetState() const
{
	if (bUsingMusicSourceBackend)
	{
		// Note this reports Stopped, not Running, while a MetaSound source is still attaching its
		// generator: UMusicClock derives state from the source, which reports Preparing until then.
		const UMusicClock* Clock = GetMusicClock(ECalibratedMusicTimebase::AudioRenderTime);
		return Clock ? Clock->GetState() : EMusicClockState::Stopped;
	}

	if (!ClockDriver)
	{
		return EMusicClockState::Stopped;
	}

	return ClockDriver->GetState();
}


float UMusicClockComponent::GetSecondsIncludingCountIn(ECalibratedMusicTimebase Timebase) const
{
	return GetSongPos(Timebase).SecondsIncludingCountIn;
}

float UMusicClockComponent::GetSecondsFromBarOne(ECalibratedMusicTimebase Timebase) const
{
	return GetSongPos(Timebase).SecondsFromBarOne;
}

float UMusicClockComponent::GetBarsIncludingCountIn(ECalibratedMusicTimebase Timebase) const
{
	return GetSongPos(Timebase).BarsIncludingCountIn;
}

float UMusicClockComponent::GetBeatsIncludingCountIn(ECalibratedMusicTimebase Timebase) const
{
	return GetSongPos(Timebase).BeatsIncludingCountIn;
}

float UMusicClockComponent::GetTicksFromBarOne(ECalibratedMusicTimebase Timebase) const
{
	const float Seconds = GetSecondsFromBarOne(Timebase);
	return GetSongMaps().MsToTick(Seconds * 1000.0f);
}

float UMusicClockComponent::GetTicksIncludingCountIn(ECalibratedMusicTimebase Timebase) const
{
	const float Seconds = GetSecondsIncludingCountIn(Timebase);
	return GetSongMaps().MsToTick(Seconds * 1000.0f);
}

FMusicTimestamp UMusicClockComponent::GetCurrentTimestamp(ECalibratedMusicTimebase Timebase) const
{
	return GetSongPos(Timebase).Timestamp;
}

FString UMusicClockComponent::GetCurrentSectionName(ECalibratedMusicTimebase Timebase) const
{
	const FMidiSongPos& SongPos = GetSongPos(Timebase);
	return SongPos.CurrentSongSection.Name;
}

int32 UMusicClockComponent::GetCurrentSectionIndex(ECalibratedMusicTimebase Timebase) const
{
	const FMidiSongPos& SongPos = GetSongPos(Timebase);
	return GetSongMaps().GetSectionIndexAtTick(SongPos.CurrentSongSection.StartTick);
}

float UMusicClockComponent::GetCurrentSectionStartMs(ECalibratedMusicTimebase Timebase) const
{
	const FMidiSongPos& SongPos = GetSongPos(Timebase);
	return GetSongMaps().TickToMs(SongPos.CurrentSongSection.StartTick);
}

float UMusicClockComponent::GetCurrentSectionLengthMs(ECalibratedMusicTimebase Timebase) const
{
	const FMidiSongPos& SongPos = GetSongPos(Timebase);
	return GetSongMaps().TickToMs(SongPos.CurrentSongSection.LengthTicks);
}

float UMusicClockComponent::GetDistanceFromCurrentBeat(ECalibratedMusicTimebase Timebase) const
{
	return FMath::Fractional(GetSongPos(Timebase).BeatsIncludingCountIn);
}

float UMusicClockComponent::GetDistanceToNextBeat(ECalibratedMusicTimebase Timebase) const
{
	return 1 - GetDistanceFromCurrentBeat(Timebase);
}

float UMusicClockComponent::GetDistanceToClosestBeat(ECalibratedMusicTimebase Timebase) const
{
	return FMath::Min(GetDistanceFromCurrentBeat(Timebase), GetDistanceToNextBeat(Timebase));
}

float UMusicClockComponent::GetDistanceFromCurrentBar(ECalibratedMusicTimebase Timebase) const
{
	return FMath::Fractional(GetSongPos(Timebase).BarsIncludingCountIn);
}

float UMusicClockComponent::GetDistanceToNextBar(ECalibratedMusicTimebase Timebase) const
{
	return 1 - GetDistanceFromCurrentBar(Timebase);
}

float UMusicClockComponent::GetDistanceToClosestBar(ECalibratedMusicTimebase Timebase) const
{
	return FMath::Min(GetDistanceFromCurrentBar(Timebase), GetDistanceToNextBar(Timebase));
}

float UMusicClockComponent::GetDeltaBar(ECalibratedMusicTimebase Timebase) const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->GetDeltaBar() : 0.0f;
	}

	return ClockDriver ? ClockDriver->GetDeltaBarF(Timebase) : 0.0f;
}

float UMusicClockComponent::GetDeltaBeat(ECalibratedMusicTimebase Timebase) const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->GetDeltaBeat() : 0.0f;
	}

	return ClockDriver ? ClockDriver->GetDeltaBeatF(Timebase) : 0.0f;
}

const TArray<FSongSection>& UMusicClockComponent::GetSongSections() const
{
	return GetSongMaps().GetSections();
}

float UMusicClockComponent::GetCountInSeconds() const
{
	return GetSongMaps().GetCountInSeconds();
}

float UMusicClockComponent::TickToMs(float Tick) const
{
	return GetSongMaps().TickToMs(Tick);
}

float UMusicClockComponent::BeatToMs(float Beat) const
{
	return GetSongMaps().GetMsAtBeat(Beat);
}

float UMusicClockComponent::MsToBeat(float Ms) const
{
	// "BeatAt" is one indexed, so we have to subtract one.
	return GetSongMaps().GetFractionalBeatAtMs(Ms) - 1.0f;
}

float UMusicClockComponent::GetMsPerBeatAtMs(float Ms) const
{
	return GetSongMaps().GetMsPerBeatAtMs(Ms);
}

float UMusicClockComponent::GetNumBeatsInBarAtMs(float Ms) const
{
	return GetSongMaps().GetNumBeatsInPulseBarAtMs(Ms);
}

float UMusicClockComponent::GetBeatInBarAtMs(float Ms) const
{
	return GetSongMaps().GetBeatInPulseBarAtMs(Ms);
}

float UMusicClockComponent::BarToMs(float Bar) const
{
	if (const FTimeSignature* TimeSigAtBar = GetSongMaps().GetTimeSignatureAtBar(static_cast<int32>(Bar)))
	{
		return BeatToMs(TimeSigAtBar->Numerator * Bar);
	}

	return 0.0f;
}

float UMusicClockComponent::GetMsPerBarAtMs(float Ms) const
{
	return GetSongMaps().GetMsPerBarAtMs(Ms);
}

FString UMusicClockComponent::GetSectionNameAtMs(float Ms) const
{
	return GetSongMaps().GetSectionNameAtMs(Ms);
}

float UMusicClockComponent::GetSectionLengthMsAtMs(float Ms) const
{
	return GetSongMaps().GetSectionLengthMsAtMs(Ms);
}

float UMusicClockComponent::GetSectionStartMsAtMs(float Ms) const
{
	return GetSongMaps().GetSectionStartMsAtMs(Ms);
}

float UMusicClockComponent::GetSectionEndMsAtMs(float Ms) const
{
	return GetSongMaps().GetSectionEndMsAtMs(Ms);
}

int32 UMusicClockComponent::GetNumSections() const
{
	return GetSongMaps().GetNumSections();
}

float UMusicClockComponent::GetSongLengthMs() const
{
	return GetSongMaps().GetSongLengthMs();
}

float UMusicClockComponent::GetSongLengthBeats() const
{
	return GetSongMaps().GetSongLengthBeats();
}

float UMusicClockComponent::GetSongLengthBars() const
{
	return GetSongMaps().GetSongLengthFractionalBars();
}

float UMusicClockComponent::GetSongRemainingMs(ECalibratedMusicTimebase Timebase) const
{
	const float SongLengthMs = GetSongMaps().GetSongLengthMs();
	return SongLengthMs <= 0.f ? 0.f : SongLengthMs - (GetSongPos(Timebase).SecondsIncludingCountIn * 1000.0f);
}

bool UMusicClockComponent::SeekedThisFrame(ECalibratedMusicTimebase Timebase) const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->SeekedThisFrame() : false;
	}

	if (ClockDriver)
	{
		return ClockDriver->SeekedThisFrame(Timebase);
	}
	return false;
}

bool UMusicClockComponent::LoopedThisFrame(ECalibratedMusicTimebase Timebase) const
{
	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->LoopedThisFrame() : false;
	}

	if (ClockDriver)
	{
		return ClockDriver->LoopedThisFrame(Timebase);
	}
	return false;
}

TOptional<FVector> UMusicClockComponent::TryGetAudioSourceLocation() const
{
	if (bUsingMusicSourceBackend)
	{
		return MusicSource ? MusicSource->TryGetAudioSourceLocation() : TOptional<FVector>();
	}

	if (ClockDriver)
	{
		return ClockDriver->TryGetAudioSourceLocation();
	}
	return {};
}

const ISongMapEvaluator& UMusicClockComponent::GetSongMaps() const
{
	const ISongMapEvaluator* SongMaps = nullptr;
	if (bUsingMusicSourceBackend)
	{
		SongMaps = MusicSource ? MusicSource->GetCurrentSongMapEvaluator() : nullptr;
	}
	else if (ClockDriver)
	{
		SongMaps = ClockDriver->GetCurrentSongMapEvaluator();
	}
	return SongMaps ? *SongMaps : DefaultMaps;
}

#if !UE_BUILD_SHIPPING
FString UMusicClockComponent::GetDisplayName() const
{
	if (!DisplayName.IsEmpty())
	{
		return DisplayName;
	}
	if (bUsingMusicSourceBackend && MusicSource)
	{
		return MusicSource->GetDisplayName();
	}
	if (ClockDriver)
	{
		return ClockDriver->GetDisplayName();
	}
	return FString::Printf(TEXT("Driverless: %s %s"), *GetNameSafe(this), *GetNameSafe(GetOwner()));
}

void UMusicClockComponent::SetDisplayName(FString Name)
{
	DisplayName = Name;
}
#endif

FMusicTimerHandle UMusicClockComponent::BP_AddTimer(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, ECalibratedMusicTimebase Timebase, bool bLooping, FOnMusicalTimerExecute TimerDelegate)
{
	if (bUsingMusicSourceBackend)
	{
		// The clock owns the timer, so the timebase picks the clock instead of riding inside the
		// timer. It also quantizes an unset start time itself.
		UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->BP_AddTimer(TimeInterval, StartTime, bLooping, TimerDelegate) : FMusicTimerHandle();
	}

	if (!StartTime.IsSet())
	{
		StartTime = Quantize(GetCurrentTimestamp(Timebase), TimeInterval.Interval, EMidiFileQuantizeDirection::Down);
	}

	return MusicTimerManager->BP_AddTimer(TimeInterval, StartTime.GetValue(), Timebase, bLooping, TimerDelegate);
}

FMusicTimerHandle UMusicClockComponent::AddTimerNative(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, ECalibratedMusicTimebase Timebase, bool bLooping, FSimpleDelegate TimerDelegate)
{
	if (bUsingMusicSourceBackend)
	{
		UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->AddTimer(TimeInterval, StartTime, bLooping, TimerDelegate) : FMusicTimerHandle();
	}

	if (!StartTime.IsSet())
	{
		StartTime = Quantize(GetCurrentTimestamp(Timebase), TimeInterval.Interval, EMidiFileQuantizeDirection::Down);
	}

	return MusicTimerManager->AddTimerNative(TimeInterval, StartTime.GetValue(), Timebase, bLooping, TimerDelegate);
}

void UMusicClockComponent::RemoveTimer(const FMusicTimerHandle& Handle)
{
	if (bUsingMusicSourceBackend)
	{
		// A handle does not say which clock owns it, but UMusicClock::NextTimerId is a static atomic,
		// so handles are unique across clocks and asking all of them is safe.
		for (TObjectPtr<UMusicClock>& Clock : Clocks)
		{
			if (Clock)
			{
				Clock->RemoveTimer(Handle);
			}
		}
		return;
	}

	MusicTimerManager->RemoveTimer(Handle);
}

void UMusicClockComponent::PauseTimer(const FMusicTimerHandle& Handle, bool bPause)
{
	if (bUsingMusicSourceBackend)
	{
		for (TObjectPtr<UMusicClock>& Clock : Clocks)
		{
			if (Clock)
			{
				Clock->PauseTimer(Handle, bPause);
			}
		}
		return;
	}

	MusicTimerManager->PauseTimer(Handle, bPause);
}

FMusicTimestamp UMusicClockComponent::Quantize(const FMusicTimestamp& Time, EMidiClockSubdivisionQuantization QuantizationInterval, EMidiFileQuantizeDirection InDirection) const
{
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float Tick = MapEvaluator.MusicTimestampToTick(Time);
	int32 QuantizedTick = MapEvaluator.QuantizeTickToNearestSubdivision(FMath::FloorToInt32(Tick), InDirection, QuantizationInterval);
	return MapEvaluator.TickToMusicTimestamp(QuantizedTick);
}

const FMidiSongPos& UMusicClockComponent::GetSongPos(ECalibratedMusicTimebase Timebase) const
{
	return GetCurrentSongPosInternal(Timebase);
}

const FMidiSongPos& UMusicClockComponent::GetPreviousSongPos(ECalibratedMusicTimebase Timebase) const
{
	return GetPreviousSongPosInternal(Timebase);
}

FMidiSongPos UMusicClockComponent::GetCurrentSmoothedAudioRenderSongPos() const
{
	return GetSongPos(ECalibratedMusicTimebase::AudioRenderTime);
}

FMidiSongPos UMusicClockComponent::GetPreviousSmoothedAudioRenderSongPos() const
{
	return GetPreviousSongPos(ECalibratedMusicTimebase::AudioRenderTime);
}

FMidiSongPos UMusicClockComponent::GetCurrentVideoRenderSongPos() const
{
	return GetSongPos(ECalibratedMusicTimebase::VideoRenderTime);
}

FMidiSongPos UMusicClockComponent::GetPreviousVideoRenderSongPos() const
{
	return GetPreviousSongPos(ECalibratedMusicTimebase::VideoRenderTime);
}

FMidiSongPos UMusicClockComponent::GetCurrentPlayerExperiencedSongPos() const
{
	return GetSongPos(ECalibratedMusicTimebase::ExperiencedTime);
}

FMidiSongPos UMusicClockComponent::GetPreviousPlayerExperiencedSongPos() const
{
	return GetPreviousSongPos(ECalibratedMusicTimebase::ExperiencedTime);
}

FMidiSongPos UMusicClockComponent::GetCurrentRawAudioRenderSongPos() const
{
	return GetSongPos(ECalibratedMusicTimebase::RawAudioRenderTime);
}

float UMusicClockComponent::MeasureSpanProgress(const FMusicalTimeSpan& Span, ECalibratedMusicTimebase Timebase) const
{
	return Span.CalcPositionInSpan(GetCurrentSongPosInternal(Timebase), GetSongMaps());
}

void UMusicClockComponent::BroadcastSongPosChanges(ECalibratedMusicTimebase Timebase)
{
	const FMidiSongPos& Basis = GetCurrentSongPosInternal(Timebase);

	// The basis for a clock can be invalid while the clock is still spinning up
	// (connecting to a metasound)
	// so check to make sure it's valid
	// otherwise we'll be broadcasting bar and beat events that don't make any sense
	// although this can mean the first Bar/Beat events will come in a fraction of a second late
	if (!Basis.IsValid())
	{
		return;
	}
	
	const int32 CurrBar = FMath::FloorToInt32(Basis.BarsIncludingCountIn);
	if (LastBroadcastBar != CurrBar)
	{
		BarEvent.Broadcast(Basis.Timestamp.Bar);
		LastBroadcastBar = CurrBar;
	}
	const int32 CurrBeat = FMath::FloorToInt32(Basis.BeatsIncludingCountIn);
	if (LastBroadcastBeat != CurrBeat)
	{
		BeatEvent.Broadcast(CurrBeat, FMath::FloorToInt32(Basis.Timestamp.Beat));
		LastBroadcastBeat = CurrBeat;
	}
	const FSongSection& SongSection = Basis.CurrentSongSection;
	if (LastBroadcastSongSection.StartTick != SongSection.StartTick || LastBroadcastSongSection.LengthTicks != SongSection.LengthTicks)
	{
		SectionEvent.Broadcast(SongSection.Name, SongSection.StartTick, SongSection.LengthTicks);
		LastBroadcastSongSection = FSongSection(SongSection.Name, SongSection.StartTick, SongSection.LengthTicks);
	}
}

const FMusicTimeDiscontinuityEvent* UMusicClockComponent::GetMusicTimeDiscontinuityEventInternal(ECalibratedMusicTimebase Timebase) const
{
	switch (Timebase)
	{
	case ECalibratedMusicTimebase::AudioRenderTime:
		return &AudioRenderMusicTimeDiscontinuityEvent;
	case ECalibratedMusicTimebase::ExperiencedTime:
		return &PlayerExperienceMusicTimeDiscontinuityEvent;
	case ECalibratedMusicTimebase::VideoRenderTime:
		return &VideoRenderMusicTimeDiscontinuityEvent;
	default:
		return nullptr;
	}
}

void UMusicClockComponent::BroadcastSeekLoopDetections(ECalibratedMusicTimebase Timebase) const
{
	if (!HasValidClockDriver())
	{
		return;
	}

	if (!SeekedThisFrame(Timebase) && !LoopedThisFrame(Timebase))
	{
		return;
	}
	
	if (const FMusicTimeDiscontinuityEvent* Event = GetMusicTimeDiscontinuityEventInternal(Timebase))
	{
		const FMidiSongPos& PrevSongPos = GetPreviousSongPosInternal(Timebase);
		const FMidiSongPos& CurrentSongPos = GetCurrentSongPosInternal(Timebase);

		if (SeekedThisFrame(Timebase))
		{
			Event->Broadcast(EMusicTimeDiscontinuityType::Seek, PrevSongPos, CurrentSongPos);
		}
		if (LoopedThisFrame(Timebase))
		{
			Event->Broadcast(EMusicTimeDiscontinuityType::Loop, PrevSongPos, CurrentSongPos);
		}
	}
}

void UMusicClockComponent::MakeDefaultSongMap()
{
	DefaultMaps.EmptyAllMaps();
	DefaultMaps.Init(Harmonix::Midi::Constants::GTicksPerQuarterNoteInt);
	DefaultMaps.GetTempoMap().AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(DefaultTempo), 0);
	DefaultMaps.GetBarMap().AddTimeSignatureAtBarIncludingCountIn(0, DefaultTimeSignatureNum, DefaultTimeSignatureDenom);
}

const FMidiSongPos& UMusicClockComponent::GetCurrentSongPosInternal(ECalibratedMusicTimebase Timebase) const
{
	static const FMidiSongPos PosZero;

	if (bUsingMusicSourceBackend)
	{
		// No clock observes the raw stream: it is the source's own unconditioned position, with no
		// calibration offset to apply.
		if (Timebase == ECalibratedMusicTimebase::RawAudioRenderTime)
		{
			return MusicSource ? MusicSource->GetCurrentRawSongPos() : PosZero;
		}

		const UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->GetCurrentSongPos() : PosZero;
	}

	if (ClockDriver)
	{
		return ClockDriver->GetCurrentSongPos(Timebase);
	}
	return PosZero;
}

const FMidiSongPos& UMusicClockComponent::GetPreviousSongPosInternal(ECalibratedMusicTimebase Timebase) const
{
	static const FMidiSongPos PosZero;

	if (bUsingMusicSourceBackend)
	{
		const UMusicClock* Clock = GetMusicClock(Timebase);
		return Clock ? Clock->GetPreviousSongPos() : PosZero;
	}

	if (ClockDriver)
	{
		return ClockDriver->GetPreviousSongPos(Timebase);
	}
	return PosZero;
}

float UMusicClockComponent::GetPositionSeconds() const
{
	if (!HasValidClockDriver())
	{
		return 0.0f;
	}

	const FMidiSongPos& SongPos = GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime);
	return SongPos.SecondsIncludingCountIn;
}

FMusicalTime UMusicClockComponent::GetPositionMusicalTime() const
{
	if (!HasValidClockDriver())
	{
		return FMusicalTime();
	}

	const FMidiSongPos& SongPos = GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime);
	if (SongPos.TimeSigDenominator < 1)
	{
		return FMusicalTime();
	}

	return GetSongMaps().GetMusicalTimeAtFractionalBar(SongPos.BarsIncludingCountIn);
}

int32 UMusicClockComponent::GetPositionAbsoluteTick() const
{
	// Note: Since this is an override of a function in the music environment system we need to
	// be sure we are using its standard ticks per quarter note units.
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float CurrentTick = MapEvaluator.FractionalBarIncludingCountInToTick(GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime).BarsIncludingCountIn);
	return FMath::FloorToInt32((CurrentTick / MapEvaluator.GetTicksPerQuarterNote()) * MusicalTime::TicksPerQuarterNote);
}


FMusicalTime UMusicClockComponent::GetPositionMusicalTime(const FMusicalTime& SourceSpaceOffset) const
{
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float CurrentTick = MapEvaluator.FractionalBarIncludingCountInToTick(GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime).BarsIncludingCountIn);
	
	float OffsetTick = MapEvaluator.FractionalBarIncludingCountInToTick(static_cast<float>(SourceSpaceOffset.FractionalBar()));
	float AdjustedTick = CurrentTick - OffsetTick;

	return MapEvaluator.GetMusicalTimeAtTick(AdjustedTick);
}

int32 UMusicClockComponent::GetPositionAbsoluteTick(const FMusicalTime& SourceSpaceOffset) const
{
	// Note: Since this is an override of a function in the music environment system we need to
	// be sure we are using its standard ticks per quarter note units.
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float CurrentTick = MapEvaluator.FractionalBarIncludingCountInToTick(GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime).BarsIncludingCountIn);
	float OffsetTick = MapEvaluator.FractionalBarIncludingCountInToTick(static_cast<float>(SourceSpaceOffset.FractionalBar()));
	float AdjustedTick = CurrentTick - OffsetTick;
	return FMath::FloorToInt32((AdjustedTick / MapEvaluator.GetTicksPerQuarterNote()) * MusicalTime::TicksPerQuarterNote);
}

FMusicalTime UMusicClockComponent::Quantize(const FMusicalTime& MusicalTime, int32 QuantizationInterval, UFrameBasedMusicMap::EQuantizeDirection Direction) const
{
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	const EMidiFileQuantizeDirection QuantizeDirection = (EMidiFileQuantizeDirection)Direction;
	// Up returns the next grid line even from a tick on the grid, so rounding a sub-tick input up onto a grid line would skip it.
	const EMidiFileQuantizeDirection TickRounding = QuantizeDirection == EMidiFileQuantizeDirection::Nearest ? EMidiFileQuantizeDirection::Nearest : EMidiFileQuantizeDirection::Down;
	int32 QuantizedTick = MapEvaluator.QuantizeTickToNearestSubdivision(MapEvaluator.GetTickAtMusicalTime(MusicalTime, TickRounding), QuantizeDirection, (EMidiClockSubdivisionQuantization) FrameBasedMusicMap::QuantiazationIntervalToQuartz(QuantizationInterval));
	return MapEvaluator.GetMusicalTimeAtTick(QuantizedTick);
}