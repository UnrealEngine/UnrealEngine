// Copyright Epic Games, Inc. All Rights Reserved.
#include "HarmonixMetasound/MusicClock/WorldTimeSourceController.h"

#include "Engine/World.h"
#include "Misc/App.h"

Harmonix::FWorldTimeSourceController::FWorldTimeSourceController(UObject* InContextObj)
	: ContextObj(InContextObj)
{
}

FString Harmonix::FWorldTimeSourceController::GetDisplayName() const
{
	return TEXT("RealTimeSourceController");
}

ECalibratedMusicTimebase Harmonix::FWorldTimeSourceController::GetTimebase() const
{
	return ECalibratedMusicTimebase::VideoRenderTime;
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
	double DeltaTime = GetDeltaTime();
	switch (TransportRequest)
	{
	default:
		LatestSourceEvent = ESourceEvent::None;
		break;
	case ETransportRequest::Stop:
		CurrentSourceState = ESourceState::Stopped;
		LatestSourceEvent = ESourceEvent::Stop;
		RunTimeSeconds = 0.0;
		break;
	case ETransportRequest::Play:
		if (CurrentSourceState == ESourceState::Stopped)
		{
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

	if (CurrentSourceState == ESourceState::Running)
	{
		RunTimeSeconds += DeltaTime;
		if (LatestSourceEvent == ESourceEvent::None)
		{
			LatestSourceEvent = ESourceEvent::Advance;
		}
	}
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
			return GameTime.GetTimeDilation();
		}
	}

	return 0.0;
}

void Harmonix::FWorldTimeSourceController::Start()
{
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

void Harmonix::FWorldTimeSourceController::Seek(double InSeekTime)
{
	TransportRequest = ETransportRequest::Seek;
	SeekRequestTime = InSeekTime;
}