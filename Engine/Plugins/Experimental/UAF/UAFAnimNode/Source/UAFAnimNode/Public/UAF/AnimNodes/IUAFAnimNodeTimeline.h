// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"

enum ETypeAdvanceAnim : int;

namespace UE::UAF
{
	struct IUAFAnimNodeTimeline
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFAnimNodeTimeline"));

		virtual ~IUAFAnimNodeTimeline() = default;
		virtual float GetCurrentTime() const = 0;
		virtual float GetLength() const = 0;
		virtual bool IsLooping() const = 0;
		virtual void SetCurrentTime(float CurrentTime) = 0;
		virtual ETypeAdvanceAnim GetTimeAdvanceResult() const = 0;
	};
}
