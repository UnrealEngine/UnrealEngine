// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "HarmonixMetasound/MusicClock/WorldTimeSourceController.h"

#include "Engine/World.h"
#include "HarmonixMidi/MusicTimeRange.h"
#include "Misc/App.h"

Harmonix::FWorldTimeSourceController::FWorldTimeSourceController(UObject* InContextObj)
	: ContextObj(InContextObj)
{
}

FString Harmonix::FWorldTimeSourceController::GetDisplayName() const
{
	return TEXT("RealTimeSourceController");
}

TOptional<FVector> Harmonix::FWorldTimeSourceController::TryGetAudioSourceLocation() const
{
	return {};
}

double Harmonix::FWorldTimeSourceController::GetDeltaTime() const
{
	if (TStrongObjectPtr<UObject> Obj = ContextObj.Pin())
	{
		if (const UWorld* World = Obj->GetWorld())
		{
			FGameTime GameTime = World->GetTime();
			return GameTime.GetDeltaWorldTimeSeconds();
		}
	}

	return 0.0;
}

void Harmonix::FWorldTimeSourceController::Update()
{
	double DeltaTime = GetDeltaTime() * Speed;

	LatestSourceEvent = ESourceEvent::None;

	switch (TransportRequest)
	{
	default:
		break;
	case ETransportRequest::Stop:
		CurrentSourceState = ESourceState::Stopped;
		LatestSourceEvent = ESourceEvent::Stop;
		RunTimeSeconds = 0.0;
		break;
	case ETransportRequest::Play:
		if (CurrentSourceState == ESourceState::Stopped)
		{
			RunTimeSeconds = SeekRequestTime;
			CurrentSourceState = ESourceState::Running;
			LatestSourceEvent = ESourceEvent::Start;
		}
		break;
	case ETransportRequest::Pause:
		if (CurrentSourceState == ESourceState::Running)
		{
			CurrentSourceState = ESourceState::Paused;
			LatestSourceEvent = ESourceEvent::Pause;
		}
		break;
	case ETransportRequest::Continue:
		if (CurrentSourceState == ESourceState::Paused)
		{
			CurrentSourceState = ESourceState::Running;
			LatestSourceEvent = ESourceEvent::Continue;
		}
		break;
	case ETransportRequest::Seek:
		if (CurrentSourceState != ESourceState::Stopped)
		{
			RunTimeSeconds = SeekRequestTime;
			LatestSourceEvent = ESourceEvent::Seek;
		}
		break;
	}
	
	if (CurrentSourceState == ESourceState::Running && LatestSourceEvent == ESourceEvent::None)
	{
		RunTimeSeconds += DeltaTime;
		LatestSourceEvent = ESourceEvent::Advance;

		if (LoopRangeSeconds.IsSet() && RunTimeSeconds >= LoopRangeSeconds->GetEnd())
		{
			RunTimeSeconds = LoopRangeSeconds->WrapTimeToRange(RunTimeSeconds);
			LatestSourceEvent = ESourceEvent::Loop;
		}
	}

	TransportRequest = ETransportRequest::None;
}

Harmonix::ESourceState Harmonix::FWorldTimeSourceController::GetCurrentSourceState() const
{
	return CurrentSourceState;
}

Harmonix::ESourceEvent Harmonix::FWorldTimeSourceController::GetLatestSourceEvent() const
{
	return LatestSourceEvent;
}

double Harmonix::FWorldTimeSourceController::GetCurrentTime() const
{
	return RunTimeSeconds;
}

float Harmonix::FWorldTimeSourceController::GetSpeed() const
{
	if (TStrongObjectPtr<UObject> Obj = ContextObj.Pin())
	{
		if (const UWorld* World = Obj->GetWorld())
		{
			FGameTime GameTime = World->GetTime();
			if (GameTime.GetDeltaRealTimeSeconds() > 0.0f)
			{
				return GameTime.GetTimeDilation() * Speed;
			}
			return Speed;
		}
	}

	return 0.0;
}

void Harmonix::FWorldTimeSourceController::SetSpeed(float InSpeed)
{
	Speed = FMath::Clamp(InSpeed, 0.01f, 10.0f);
}

void Harmonix::FWorldTimeSourceController::Start(float InStartTime)
{
	SeekRequestTime = InStartTime;
	TransportRequest = ETransportRequest::Play;
}

void Harmonix::FWorldTimeSourceController::Stop()
{
	TransportRequest = ETransportRequest::Stop;
}

void Harmonix::FWorldTimeSourceController::Pause()
{
	TransportRequest = ETransportRequest::Pause;
}

void Harmonix::FWorldTimeSourceController::Continue()
{
	TransportRequest = ETransportRequest::Continue;
}

void Harmonix::FWorldTimeSourceController::Seek(float InSeekTime)
{
	TransportRequest = ETransportRequest::Seek;
	SeekRequestTime = FMath::Max(InSeekTime, 0.0f);
}

void Harmonix::FWorldTimeSourceController::RequestSetLoop(float StartSeconds, float LengthSeconds)
{
	LoopRangeSeconds.Reset();
	if (LengthSeconds > 0.0f)
	{
		const float EndSeconds = StartSeconds + LengthSeconds;
		if (EndSeconds > StartSeconds)
		{
			LoopRangeSeconds = FTimeRange(StartSeconds, EndSeconds - StartSeconds);
		}
	}
}

void Harmonix::FWorldTimeSourceController::RequestClearLoop()
{
	LoopRangeSeconds.Reset();
}

TOptional<Harmonix::FTimeRange> Harmonix::FWorldTimeSourceController::GetLoopRange() const
{
	return LoopRangeSeconds;
}
