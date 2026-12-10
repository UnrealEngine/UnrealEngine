// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ITimeManagementModule.h"
#include "TimedDataInputCollection.h"
#include "CommonFrameRates.h"


DEFINE_LOG_CATEGORY(LogTimeManagement)

// Defined in TimeManagementEngineBridge.cpp. Installs/clears the ITimeManagementEngineBridge that lets
// Engine query common frame rates without depending on the TimeManagement module.
extern void RegisterTimeManagementEngineBridge();
extern void UnregisterTimeManagementEngineBridge();

class FTimeManagementModule : public ITimeManagementModule
{
public:
	virtual void StartupModule() override { RegisterTimeManagementEngineBridge(); }
	virtual void ShutdownModule() override { UnregisterTimeManagementEngineBridge(); }

	virtual FTimedDataInputCollection& GetTimedDataInputCollection() override { return Collection; }
	virtual TArrayView<const struct FCommonFrameRateInfo> GetAllCommonFrameRates() override { return FCommonFrameRates::GetAll(); }

	virtual TSharedRef<SFrameRatePicker> CreateFrameRatePicker(SFrameRatePicker::FArguments Arguments) override
	{
		return SArgumentNew(Arguments, SFrameRatePicker);
	}
	
private:
	FTimedDataInputCollection Collection;
};

IMPLEMENT_MODULE(FTimeManagementModule, TimeManagement);