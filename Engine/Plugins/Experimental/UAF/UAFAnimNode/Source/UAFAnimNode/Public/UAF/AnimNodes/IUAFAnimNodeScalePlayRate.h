// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescInterfaceId.h"

namespace UE::UAF
{
	struct IUAFAnimNodeScalePlayRate
	{
		static constexpr FUAFAnimNodeDescInterfaceId InterfaceId = FUAFAnimNodeDescInterfaceId::MakeFromString(TEXT("IUAFAnimNodeScalePlayRate"));

		virtual ~IUAFAnimNodeScalePlayRate() = default;

		// Sets the play rate
		// This clears any existing bindings
		virtual void SetPlayRate(float PlayRate) = 0;
	};
}
