// Copyright Epic Games, Inc. All Rights Reserved.
#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Components/MetasoundMusicClockDriver.h"
#include "HarmonixMetasound/Components/WallClockMusicClockDriver.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMidi/MusicTimeSpan.h"
#include "Components/AudioComponent.h"
#include "Templates/SharedPointer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicClockComponent)

DEFINE_LOG_CATEGORY(LogMusicClock)

UMusicClockComponent::UMusicClockComponent()
{
	MakeDefaultSongMap();
	PrimaryComponentTick.bCanEverTick = true;
	// We want the music player and clocks to tick before other components, which default to the TG_DuringPhysics group.
	// Though, this means any other TG_PrePhysics group actors or components that care about accurate song time will
	// want to manually add a tick prerequisite on this component.
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

UMusicClockComponent* UMusicClockComponent::CreateMetasoundDrivenMusicClock(UObject* WorldContextObject, UAudioComponent* InAudioComponent, FName MetasoundOutputPinName, bool Start)
{
	UMusicClockComponent* NewClock = NewObject<UMusicClockComponent>(WorldContextObject);
	if (!NewClock->GetOwner())
	{
		UE_LOG(LogMusicClock, Warning, TEXT("Can't create a music clock in a non-actor context!"));
		return nullptr;
	}
	NewClock->RegisterComponent();
	NewClock->DriveMethod = EMusicClockDriveMethod::MetaSound;
	NewClock->MetasoundOutputName = MetasoundOutputPinName;
	NewClock->ConnectToMetasoundOnAudioComponent(InAudioComponent);
	if (Start)
	{
		NewClock->Start();
	}
	return NewClock;
}

UMusicClockComponent* UMusicClockComponent::CreateWallClockDrivenMusicClock(UObject* WorldContextObject, UMidiFile* InTempoMap, bool Start)
{
	UMusicClockComponent* NewClock = NewObject<UMusicClockComponent>(WorldContextObject);
	if (!NewClock->GetOwner())
	{
		UE_LOG(LogMusicClock, Warning, TEXT("Can't create a music clock in a non-actor context!"));
		return nullptr;
	}
	NewClock->RegisterComponent();
	NewClock->ConnectToWallClockForMidi(InTempoMap);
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
	return ConnectToMetasound();
}

void UMusicClockComponent::ConnectToWallClockForMidi(UMidiFile* InTempoMap)
{
	DriveMethod = EMusicClockDriveMethod::WallClock;
	TempoMap = InTempoMap;
	ConnectToWallClock();
}

void UMusicClockComponent::EnsureClockIsValidForGameFrameFromSubsystem()
{
	if (ClockDriver)
	{
		ClockDriver->EnsureClockIsValidForGameFrame();
	}
}

void UMusicClockComponent::CreateClockDriver()
{
	if (DriveMethod == EMusicClockDriveMethod::WallClock || !::IsValid(MetasoundsAudioComponent))
	{
		ConnectToWallClock();
	}
	else
	{
		ConnectToMetasound();
	}
}

bool UMusicClockComponent::ConnectToMetasound()
{
	check(DriveMethod == EMusicClockDriveMethod::MetaSound);
	if (!::IsValid(MetasoundsAudioComponent))
	{
		return false;
	}
	DisconnectFromClockDriver();
	TSharedPtr<FMetasoundMusicClockDriver> MetasoundClockDriver = MakeShared<FMetasoundMusicClockDriver>(this);
	bool Connected = MetasoundClockDriver->ConnectToAudioComponentsMetasound(
		MetasoundsAudioComponent,
		MetasoundOutputName,
		UMetasoundGeneratorHandle::FOnAttached::FDelegate::CreateLambda([this](){ MusicClockConnectedEvent.Broadcast(); }),
		UMetasoundGeneratorHandle::FOnDetached::FDelegate::CreateLambda([this](){ MusicClockDisconnectedEvent.Broadcast(); }));
	MetasoundClockDriver->RunPastMusicEnd = RunPastMusicEnd;
	ClockDriver = MoveTemp(MetasoundClockDriver);
	return Connected;
}

void UMusicClockComponent::ConnectToWallClock()
{
	// we don't 'check' that the driver mode is wall clock here because if the driver mode is metasound and we can't 
	// connect for some reason we will fall back to this clock driver!
	DisconnectFromClockDriver();
	ClockDriver = MakeShared<FWallClockMusicClockDriver>(TempoMap, this);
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
	if (ClockDriver != nullptr)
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
	return ClockDriver ? ClockDriver->CurrentRawAudioRenderSongPos : PosZero;
}

void UMusicClockComponent::BeginPlay()
{
	BeginPlayInternal();
	Super::BeginPlay();
}

void UMusicClockComponent::BeginPlayInternal()
{
	if (!ClockDriver)
	{
		CreateClockDriver();
	}
	UMidiClockUpdateSubsystem::TrackMusicClockComponent(this);
}

void UMusicClockComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
	EndPlayInternal();
}

void UMusicClockComponent::EndPlayInternal()
{
	UMidiClockUpdateSubsystem::StopTrackingMusicClockComponent(this);
	DisconnectFromClockDriver();
}

void UMusicClockComponent::TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	TickComponentInternal();
}

void UMusicClockComponent::TickComponentInternal()
{
	if (ClockDriver)
	{
		if (ClockDriver->GetState() == EMusicClockState::Running)
		{
			BroadcastSongPosChanges();
			BroadcastSeekLoopDetections();	
		}
	}
}

void UMusicClockComponent::SetTempoMapForWallClock(UMidiFile* InTempoMap)
{
	TempoMap = InTempoMap;
	if (ClockDriver)
	{
		UE_LOG(LogMusicClock, Log, TEXT("Tempo Maps have changed! Clock requires restart"));
	}
}

void UMusicClockComponent::SetDefaultSongMapsTempoAndTimeSignature(float InTempo, int32 InTimeSignatureNumerator, int32 InTimeSignatureDenominator)
{
	if (Tempo <= 1.0f)
	{
		UE_LOG(LogMusicClock, Warning, TEXT("MusicClock setting default song maps, clamping tempo to 1.0f"));
	}

	if (InTimeSignatureDenominator < 1)
	{
		UE_LOG(LogMusicClock, Warning, TEXT("MusicClock setting default song maps, clamping Time Signature Numerator to 1"));
	}

	if (InTimeSignatureNumerator < 1)
	{
		UE_LOG(LogMusicClock, Warning, TEXT("MusicClock setting default song maps, clamping Time Signature Denominator to 1"))
	}
	
	Tempo = FMath::Max(InTempo, 1.0f);
	TimeSignatureNum = FMath::Max(InTimeSignatureNumerator, 1);
	TimeSignatureDenom = FMath::Max(InTimeSignatureDenominator, 1);
	CurrentBeatDurationSec = (60.0f / Tempo) / CurrentClockAdvanceRate;
    CurrentBarDurationSec = ((TimeSignatureNum * CurrentBeatDurationSec) / (TimeSignatureDenom / 4.0f)) / CurrentClockAdvanceRate;
	if (ClockDriver)
	{
		UE_LOG(LogMusicClock, Log, TEXT("Default Song Maps have changed! Clock requires restart"));
	}
}

void UMusicClockComponent::SetRunPastMusicEnd(bool bRunPastMusicEnd)
{
	RunPastMusicEnd = bRunPastMusicEnd;
	if (TSharedPtr<FMetasoundMusicClockDriver> MetasoundClockDriver = StaticCastSharedPtr<FMetasoundMusicClockDriver>(ClockDriver))
	{
		MetasoundClockDriver->RunPastMusicEnd = bRunPastMusicEnd;
	}
}

bool UMusicClockComponent::GetRunPastMusicEnd() const
{
	if (TSharedPtr<FMetasoundMusicClockDriver> MetasoundClockDriver = StaticCastSharedPtr<FMetasoundMusicClockDriver>(ClockDriver))
	{
		return MetasoundClockDriver->RunPastMusicEnd;
	}
	return RunPastMusicEnd;
}

float UMusicClockComponent::GetTempo() const
{
	if (ClockDriver)
	{
		return ClockDriver->Tempo;
	}
	if (!DefaultMaps.IsEmpty())
	{
		return DefaultMaps.GetTempoAtTick(0);
	}
	return Tempo;
}

int UMusicClockComponent::GetTimeSignatureNumerator() const
{
	if (ClockDriver)
	{
		return ClockDriver->TimeSignatureNum;
	}
	if (!DefaultMaps.IsEmpty())
	{
		if (const FTimeSignature* TimeSig = DefaultMaps.GetTimeSignatureAtTick(0))
		{
			return TimeSig->Numerator;
		}
	}
	return TimeSignatureNum;
}

int UMusicClockComponent::GetTimeSignatureDenominator() const
{
	if (ClockDriver)
	{
		return ClockDriver->TimeSignatureNum;
	}
	if (!DefaultMaps.IsEmpty())
	{
		if (const FTimeSignature* TimeSig = DefaultMaps.GetTimeSignatureAtTick(0))
		{
			return TimeSig->Denominator;
		}
	}
	return TimeSignatureDenom;
}

float UMusicClockComponent::GetCurrentBarDurationSeconds() const
{
	if (ClockDriver)
	{
		return ClockDriver->CurrentBarDurationSec;
	}
	
	if (!DefaultMaps.IsEmpty())
	{
		float CurrentTempo = GetTempo();
		float CurrentTimeSigNum = GetTimeSignatureNumerator();
		float CurrentTimeSigDen = GetTimeSignatureDenominator();
		if (CurrentTempo > 0 && CurrentClockAdvanceRate > 0)
		{
			float BeatDuration = (60.0f / CurrentTempo) / CurrentClockAdvanceRate;
            return ((CurrentTimeSigNum * BeatDuration) / (CurrentTimeSigDen / 4.0f)) / CurrentClockAdvanceRate;
		}
	}
	return CurrentBarDurationSec;
}

float UMusicClockComponent::GetCurrentBeatDurationSeconds() const
{
	if (ClockDriver)
	{
		return ClockDriver->CurrentBarDurationSec;
	}
	
	if (!DefaultMaps.IsEmpty())
	{
		float CurrentTempo = GetTempo();
		if (CurrentTempo > 0 && CurrentClockAdvanceRate > 0)
		{
			return (60.0f / CurrentTempo) / CurrentClockAdvanceRate;
		}
	}
	return CurrentBarDurationSec;
}

float UMusicClockComponent::GetCurrentClockAdvanceRate() const
{
	return ClockDriver ? ClockDriver->CurrentClockAdvanceRate : CurrentClockAdvanceRate;
}

void UMusicClockComponent::Start()
{
	MakeDefaultSongMap();
	if (!ClockDriver)
	{
		CreateClockDriver();
	}
	ClockDriver->Start();
	LastBroadcastBeat = -1;
	LastBroadcastBar  = -1;
	PlayStateEvent.Broadcast(EMusicClockState::Running);
}

void UMusicClockComponent::Pause()
{
	if (!ClockDriver)
	{
		return;
	}

	if (ClockDriver->GetState() != EMusicClockState::Running)
	{
		return;
	}
	ClockDriver->Pause();
	PlayStateEvent.Broadcast(EMusicClockState::Paused);
}

void UMusicClockComponent::Continue()
{
	if (!ClockDriver)
	{
		return;
	}
	
	if (ClockDriver->GetState() != EMusicClockState::Paused)
	{
		return;
	}
	ClockDriver->Continue();
	PlayStateEvent.Broadcast(EMusicClockState::Running);
}

void UMusicClockComponent::Stop()
{
	if (!ClockDriver)
	{
		return;
	}
	ClockDriver->Stop();
	PlayStateEvent.Broadcast(EMusicClockState::Stopped);
}

EMusicClockState UMusicClockComponent::GetState() const
{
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
	if (ClockDriver)
	{
		switch (Timebase)
		{
		case ECalibratedMusicTimebase::RawAudioRenderTime: return ClockDriver->RawAudioRenderDeltaBarF;
		case ECalibratedMusicTimebase::AudioRenderTime:    return ClockDriver->AudioRenderDeltaBarF;
		case ECalibratedMusicTimebase::ExperiencedTime:	   return ClockDriver->PlayerExperienceDeltaBarF;
		case ECalibratedMusicTimebase::VideoRenderTime:
		default:                                           return ClockDriver->VideoRenderDeltaBarF;
		}
	}
	return 0.0f;
}

float UMusicClockComponent::GetDeltaBeat(ECalibratedMusicTimebase Timebase) const
{
	if (ClockDriver)
	{
		switch (Timebase)
		{
		case ECalibratedMusicTimebase::RawAudioRenderTime: return ClockDriver->RawAudioRenderDeltaBeatF;
		case ECalibratedMusicTimebase::AudioRenderTime:    return ClockDriver->AudioRenderDeltaBeatF;
		case ECalibratedMusicTimebase::ExperiencedTime:	   return ClockDriver->PlayerExperienceDeltaBeatF;
		case ECalibratedMusicTimebase::VideoRenderTime:
		default:                                           return ClockDriver->VideoRenderDeltaBeatF;
		}
	}
	return 0.0f;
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
		return BeatToMs(static_cast<float>(TimeSigAtBar->Numerator) * Bar);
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
	if (ClockDriver)
	{
		return ClockDriver->SeekedThisFrame(Timebase);
	}
	return false;
}

bool UMusicClockComponent::LoopedThisFrame(ECalibratedMusicTimebase Timebase) const
{
	if (ClockDriver)
	{
		return ClockDriver->LoopedThisFrame(Timebase);
	}
	return false;
}

const ISongMapEvaluator& UMusicClockComponent::GetSongMaps() const
{
	const ISongMapEvaluator* SongMaps = ClockDriver ? ClockDriver->GetCurrentSongMapEvaluator() : nullptr;
	return SongMaps ? *SongMaps : DefaultMaps;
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

void UMusicClockComponent::BroadcastSongPosChanges()
{
	const FMidiSongPos& Basis = GetCurrentSongPosInternal(TimebaseForBarAndBeatEvents);

	// BUG There's a bug here.  We should probably check Basis for being valid
	// before taking any action.  Something like: if (!Basis->IsValid()) return;
	// But that's potentially a big change so do it as a separate checkin -jwf
	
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

const FMusicTimeDiscontinuityEvent* UMusicClockComponent::GetMusicTimeDiscontinuityEventEventInternal(ECalibratedMusicTimebase Timebase) const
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

void UMusicClockComponent::BroadcastSeekLoopDetections() const
{
	auto BroadcastSeekLoopEvents = [this](ECalibratedMusicTimebase Timebase)
	{
		if (!ClockDriver)
		{
			return;
		}

		if (!SeekedThisFrame(Timebase) && !LoopedThisFrame(Timebase))
		{
			return;
		}
		
		const FMusicTimeDiscontinuityEvent* Event = GetMusicTimeDiscontinuityEventEventInternal(Timebase);
		
		if (Event == nullptr)
		{
			return;
		}
	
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
	};

	BroadcastSeekLoopEvents(ECalibratedMusicTimebase::AudioRenderTime);
	BroadcastSeekLoopEvents(ECalibratedMusicTimebase::ExperiencedTime);
	BroadcastSeekLoopEvents(ECalibratedMusicTimebase::VideoRenderTime);
}

void UMusicClockComponent::MakeDefaultSongMap()
{
	DefaultMaps.EmptyAllMaps();
	DefaultMaps.Init(Harmonix::Midi::Constants::GTicksPerQuarterNoteInt);
	DefaultMaps.GetTempoMap().AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(Tempo), 0);
	DefaultMaps.GetBarMap().AddTimeSignatureAtBarIncludingCountIn(0, TimeSignatureNum, TimeSignatureDenom);
}

const FMidiSongPos& UMusicClockComponent::GetCurrentSongPosInternal(ECalibratedMusicTimebase Timebase) const
{
	if (ClockDriver)
	{
		return ClockDriver->GetCurrentSongPos(Timebase);
	}
	static const FMidiSongPos PosZero;
	return PosZero;
}

const FMidiSongPos& UMusicClockComponent::GetPreviousSongPosInternal(ECalibratedMusicTimebase Timebase) const
{
	if (ClockDriver)
	{
		return ClockDriver->GetPreviousSongPos(Timebase);
	}

	static const FMidiSongPos PosZero;
	return PosZero;
}

FMusicalTime UMusicClockComponent::GetMusicalTime() const
{
	FMusicalTime Result;
	if (!ClockDriver)
	{
		return Result;
	}
	
	const FMidiSongPos& SongPos = ClockDriver->GetCurrentSongPos(ECalibratedMusicTimebase::VideoRenderTime);
	if (SongPos.TimeSigDenominator < 1)
	{
		return Result;
	}

	Result.Bar = SongPos.Timestamp.Bar - 1;
	Result.TicksPerBeat = (MusicalTime::TicksPerQuarterNote * 4 / SongPos.TimeSigDenominator);
	Result.TicksPerBar = Result.TicksPerBeat * SongPos.TimeSigNumerator;
	Result.TickInBar = static_cast<int32>((SongPos.Timestamp.Beat - 1.0f) * static_cast<float>(Result.TicksPerBeat));
	return Result;
}

int32 UMusicClockComponent::GetAbsoluteTickPosition() const
{
	// Note: Since this is an override of a function in the music environment system we need to
	// be sure we are using its standard ticks per quarter note units.
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float CurrentTick = MapEvaluator.FractionalBarIncludingCountInToTick(GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime).BarsIncludingCountIn);
	return FMath::FloorToInt32((CurrentTick / static_cast<float>(MapEvaluator.GetTicksPerQuarterNote())) * static_cast<float>(MusicalTime::TicksPerQuarterNote));
}


FMusicalTime UMusicClockComponent::GetMusicalTimeWithSourceSpaceOffset(const FMusicalTime& Offset) const
{
	FMusicalTime Result;
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float CurrentTick = MapEvaluator.FractionalBarIncludingCountInToTick(GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime).BarsIncludingCountIn);
	
	float OffsetTick = MapEvaluator.FractionalBarIncludingCountInToTick(static_cast<float>(Offset.FractionalBar()));
	float AdjustedTick = CurrentTick - OffsetTick;

	const FTimeSignature* TimeSignature = MapEvaluator.GetTimeSignatureAtTick(FMath::FloorToInt32(AdjustedTick));
	FMusicTimestamp Timestamp = MapEvaluator.TickToMusicTimestamp(AdjustedTick);
	Result.Bar = Timestamp.Bar - 1;
	Result.TicksPerBeat = (MusicalTime::TicksPerQuarterNote * 4 / TimeSignature->Denominator);
	Result.TicksPerBar = Result.TicksPerBeat * TimeSignature->Numerator;
	Result.TickInBar = static_cast<int32>((Timestamp.Beat - 1.0f) * static_cast<float>(Result.TicksPerBeat));
	return Result;
}

int32 UMusicClockComponent::GetAbsoluteTickPositionWithSourceSpaceOffset(const FMusicalTime& Offset) const
{
	// Note: Since this is an override of a function in the music environment system we need to
	// be sure we are using its standard ticks per quarter note units.
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float CurrentTick = MapEvaluator.FractionalBarIncludingCountInToTick(GetCurrentSongPosInternal(ECalibratedMusicTimebase::VideoRenderTime).BarsIncludingCountIn);
	float OffsetTick = MapEvaluator.FractionalBarIncludingCountInToTick(static_cast<float>(Offset.FractionalBar()));
	float AdjustedTick = CurrentTick - OffsetTick;
	return FMath::FloorToInt32((AdjustedTick / static_cast<float>(MapEvaluator.GetTicksPerQuarterNote())) * static_cast<float>(MusicalTime::TicksPerQuarterNote));
}

FMusicalTime UMusicClockComponent::Quantize(const FMusicalTime& MusicalTime, int32 QuantizationInterval, UFrameBasedMusicMap::EQuantizeDirection Direction) const
{
	FMusicalTime Result;
	const ISongMapEvaluator& MapEvaluator = GetSongMaps();
	float Tick = MapEvaluator.FractionalBarIncludingCountInToTick(static_cast<float>(MusicalTime.FractionalBar()));
	int32 QuantizedTick = MapEvaluator.QuantizeTickToNearestSubdivision(FMath::FloorToInt32(Tick), (EMidiFileQuantizeDirection)Direction, (EMidiClockSubdivisionQuantization) FrameBasedMusicMap::QuantiazationIntervalToQuartz(QuantizationInterval));
	FMusicTimestamp Timestamp = MapEvaluator.TickToMusicTimestamp(QuantizedTick);
	const FTimeSignature* TimeSignature = MapEvaluator.GetTimeSignatureAtTick(QuantizedTick);
	check(TimeSignature);
	Result.Bar = Timestamp.Bar - 1;
	Result.TicksPerBeat = (MusicalTime::TicksPerQuarterNote * 4 / TimeSignature->Denominator);
	Result.TicksPerBar = Result.TicksPerBeat * TimeSignature->Numerator;
	Result.TickInBar = static_cast<int32>((Timestamp.Beat - 1.0f) * static_cast<float>(Result.TicksPerBeat));
	return Result;
}

