// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "FrameBasedMusicMap.h"
#include "MusicEnvironmentClockSource.h"
#include "UObject/Interface.h"

#include "MusicEnvironmentMetronome.generated.h"

// This class does not need to be modified.
UINTERFACE()
class UMusicEnvironmentMetronome : public UMusicEnvironmentClockSource
{
	GENERATED_BODY()
};

/**
 * A music environment system that can spawn metronomes will have to return an 
 * instance of a UObject that implements this interface from its "MovieSceneMetronomeSpawner". 
 */
class MUSICENVIRONMENT_API IMusicEnvironmentMetronome : public IMusicEnvironmentClockSource
{
	GENERATED_BODY()

	// Add interface functions to this class. This is the class that will be inherited to implement this interface.
public:
	void SetMusicMap(UFrameBasedMusicMap* InMusicMap);

	virtual bool Initialize(UWorld* InWorld) = 0;
	virtual void Tick(float DeltaSeconds) = 0;
	virtual void Start(double FromSeconds = 0.0) = 0;
	virtual void Seek(double ToSeconds) = 0;
	virtual void Stop() = 0;
	virtual void Pause() = 0;
	virtual void Resume() = 0;

	bool SetTempo(float Bpm);
	virtual float GetCurrentTempo() = 0;
	virtual double GetCurrentPositionSeconds() = 0;
	
protected:
	virtual void OnMusicMapSet() = 0;
	virtual bool OnSetTempo(const float Bpm) = 0;
	TStrongObjectPtr<UFrameBasedMusicMap> MusicMap;
};
