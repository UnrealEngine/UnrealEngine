// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/TimeManagementEngineBridge.h"

#include "CommonFrameRates.h"

namespace UE::TimeManagement::Private
{
	/** TimeManagement-side implementation of the Engine-defined ITimeManagementEngineBridge. */
	class FTimeManagementEngineBridge : public ITimeManagementEngineBridge
	{
	public:
		virtual void GetCommonFrameRates(TArray<FFrameRate>& OutFrameRates) const override
		{
			const TArrayView<const FCommonFrameRateInfo> AllFrameRates = FCommonFrameRates::GetAll();
			OutFrameRates.Reserve(OutFrameRates.Num() + AllFrameRates.Num());
			for (const FCommonFrameRateInfo& Info : AllFrameRates)
			{
				OutFrameRates.Add(Info.FrameRate);
			}
		}
	};

	static FTimeManagementEngineBridge GTimeManagementEngineBridge;
}

void RegisterTimeManagementEngineBridge()
{
	SetTimeManagementEngineBridge(&UE::TimeManagement::Private::GTimeManagementEngineBridge);
}

void UnregisterTimeManagementEngineBridge()
{
	SetTimeManagementEngineBridge(nullptr);
}
