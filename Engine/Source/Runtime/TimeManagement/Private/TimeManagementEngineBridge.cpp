// Copyright Epic Games, Inc. All Rights Reserved.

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
