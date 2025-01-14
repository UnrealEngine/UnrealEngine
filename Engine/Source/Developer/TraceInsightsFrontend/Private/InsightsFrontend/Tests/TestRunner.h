// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if !UE_BUILD_SHIPPING && !WITH_EDITOR

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreMisc.h"

#include "InsightsFrontend/ITraceInsightsFrontendModule.h"

DECLARE_LOG_CATEGORY_EXTERN(InsightsTestRunner, Log, All);

namespace UE::Insights
{

class FTestRunner : public TSharedFromThis<FTestRunner>
{
public:
	virtual ~FTestRunner() {}

	static TSharedPtr<FTestRunner> CreateInstance();
	static TSharedPtr<FTestRunner> Get();

	void Initialize();
	void ScheduleCommand(const FString& InCmd) { ScheduledCommand = InCmd; }
	void Run();

	bool Tick(float DeltaTime);
private:
	FString ScheduledCommand;
	FTickerDelegate OnTick;

	/** Handle to the registered OnTick. */
	FTSTicker::FDelegateHandle OnTickHandle;

	bool bIsRunningTests = false;
	static TSharedPtr<FTestRunner> Instance;
};

} // namespace UE::Insights

#endif //!UE_BUILD_SHIPPING && !WITH_EDITOR
