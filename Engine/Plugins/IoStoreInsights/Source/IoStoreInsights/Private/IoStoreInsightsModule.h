// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "IoStoreInsightsTraceModule.h"
#include "ViewModels/IoStoreInsightsTimingViewExtender.h"

namespace UE::IoStoreInsights
{
	class FIoStoreInsightsModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

	private:
		FIoStoreInsightsTraceModule TraceModule;
		FIoStoreInsightsTimingViewExtender TimingViewExtender;
	};

} // namespace UE::IoStoreInsights
