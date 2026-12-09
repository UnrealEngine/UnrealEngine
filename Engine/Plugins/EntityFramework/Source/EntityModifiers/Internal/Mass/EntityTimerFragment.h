// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IEntityTimerInterface.h"
#include "Containers/StaticArray.h"
#include "Mass/EntityElementTypes.h"
#include "UObject/WeakInterfacePtr.h"
#include "EntityTimerFragment.generated.h"

#define UE_API ENTITYMODIFIERS_API

class IEntityTimerInterface;

/** Fragment holding timer values and a callback object to call when the timer is finished */
USTRUCT()
struct FEntityTimerFragment : public FMassFragment
{
	GENERATED_BODY()

	FEntityTimerFragment() = default;
	UE_API FEntityTimerFragment(TNotNull<IEntityTimerInterface*> InTimer, double InTime, FName InEventName = IEntityTimerInterface::FinishEvent);
	UE_API void Play();
	UE_API void Pause();
	UE_API void Stop();
	UE_API void AddOrUpdateEvent(FName InEventName, double InTimeOffsetFromStart);

	static constexpr int32 MaxEvents = 3; 
	
	TWeakInterfacePtr<IEntityTimerInterface> Timer;
	double CurrentTime = 0.0;
	double PreviousClockTime = 0.0;
	struct FEvent
	{
		FName EventName;
		double Time = 0.0;
	};
	TStaticArray<FEvent, MaxEvents> Events;
	uint8 EventCount = 0;
	enum class EState : uint8
	{
		Paused,
		Playing,
	} State = EState::Paused;
	bool bIsLooping = false;
};

#undef UE_API