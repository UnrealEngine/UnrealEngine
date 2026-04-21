// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"

enum ETypeAdvanceAnim : int;

namespace UE::UAF
{
	struct FUAFAnimNodeTimelineState
	{
		float CurrentTime = 0;
		float Duration = 0;
		bool bIsLooping = false;
		bool bHasLooped = false;
		bool bHasFinished = false;
	};
	
	struct IUAFAnimNodeTimeline
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFAnimNodeTimeline"));

		virtual ~IUAFAnimNodeTimeline() = default;
		
		virtual void GetState(FUAFAnimNodeTimelineState& OutTimelineState) const = 0;
		virtual void SetCurrentTime(float CurrentTime) = 0;
	};
}
