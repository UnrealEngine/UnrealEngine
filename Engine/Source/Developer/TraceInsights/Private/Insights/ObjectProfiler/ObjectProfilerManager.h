// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/Ticker.h"
#include "Framework/Commands/UICommandList.h"
#include "Templates/SharedPointer.h"
#include "Logging/LogMacros.h"

// TraceInsightsCore
#include "InsightsCore/Common/AvailabilityCheck.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/IUnrealInsightsModule.h"

namespace UE::Insights::ObjectProfiler
{

DECLARE_LOG_CATEGORY_EXTERN(LogObjectProfiler, Log, All);

class SObjectTableTreeView;

struct FObjectProfilerTabs
{
	// Tab identifiers
	static const FName ObjectsTableTreeViewTabId;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * This class manages the Object Profiler state and settings.
 */
class FObjectProfilerManager : public TSharedFromThis<FObjectProfilerManager>, public IInsightsComponent
{
public:
	/** Creates the Object Profiler manager, only one instance can exist. */
	FObjectProfilerManager(TSharedRef<FUICommandList> InCommandList);

	/** Virtual destructor. */
	virtual ~FObjectProfilerManager();

	/** Creates an instance of the ObjectProfiler manager. */
	static TSharedPtr<FObjectProfilerManager> CreateInstance();

	/**
	 * @return the global instance of the Object Profiler manager.
	 * This is an internal singleton and cannot be used outside TraceInsights.
	 * For external use:
	 *     IUnrealInsightsModule& Module = FModuleManager::Get().LoadModuleChecked<IUnrealInsightsModule>("TraceInsights");
	 *     Module.GetObjectProfilerManager();
	 */
	static TSharedPtr<FObjectProfilerManager> Get();

	//////////////////////////////////////////////////
	// IInsightsComponent

	virtual void Initialize(IUnrealInsightsModule& InsightsModule) override;
	virtual void Shutdown() override;
	virtual void RegisterMajorTabs(IUnrealInsightsModule& InsightsModule) override;
	virtual void UnregisterMajorTabs() override;
	virtual void OnWindowClosedEvent() override;

	//////////////////////////////////////////////////

	TSharedRef<SDockTab> SpawnTab_ObjectsTableTreeView(const FSpawnTabArgs& Args);
	bool CanSpawnTab_ObjectsTableTreeView(const FSpawnTabArgs& Args);
	void OnObjectsTableTreeViewTabClosed(TSharedRef<SDockTab> TabBeingClosed);

	//////////////////////////////////////////////////

	bool IsAvailable() { return bIsAvailable; }

	void OnSessionChanged();

private:
	bool Tick(float DeltaTime);

	void RegisterTimingProfilerLayoutExtensions(FInsightsMajorTabExtender& InOutExtender);

private:
	bool bIsInitialized;
	bool bIsAvailable;
	FAvailabilityCheck AvailabilityCheck;

	/** The delegate to be invoked when this manager ticks. */
	FTickerDelegate OnTick;

	/** Handle to the registered OnTick. */
	FTSTicker::FDelegateHandle OnTickHandle;

	/** A shared pointer to the global instance of the Object Profiler manager. */
	static TSharedPtr<FObjectProfilerManager> Instance;

	TWeakPtr<FTabManager> TimingTabManager;

	TSharedPtr<SObjectTableTreeView> ObjectsTableTreeView;
};

} // namespace UE::Insights::ObjectProfiler
