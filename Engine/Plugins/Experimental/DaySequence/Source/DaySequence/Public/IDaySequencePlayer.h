// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/QualifiedFrameTime.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class UDaySequencePlayer;

namespace UE::DaySequence
{
class DAYSEQUENCE_API FOverrideUpdateIntervalHandle
{
public:
	FOverrideUpdateIntervalHandle(UDaySequencePlayer* InPlayer);
	~FOverrideUpdateIntervalHandle();

	void StartOverriding();
	void StopOverriding();

private:
	TWeakObjectPtr<UDaySequencePlayer> WeakPlayer;

	bool bIsOverriding;
};
}

class DAYSEQUENCE_API IDaySequencePlayer
{
public:
	
	virtual void Pause() = 0;

	virtual FQualifiedFrameTime GetCurrentTime() const = 0;
	
	virtual FQualifiedFrameTime GetDuration() const = 0;
	
	virtual void SetIgnorePlaybackReplication(bool bState) = 0;

	virtual TSharedPtr<UE::DaySequence::FOverrideUpdateIntervalHandle> GetOverrideUpdateIntervalHandle() = 0;
};