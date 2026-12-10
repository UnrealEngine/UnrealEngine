// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Ticker.h"
#include "Framework/Commands/UICommandList.h"
#include "Templates/SharedPointer.h"

// TraceInsightsCore
#include "InsightsCore/Common/AvailabilityCheck.h"

// TraceInsights
#include "Insights/IUnrealInsightsModule.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE::Insights::FileActivityProfiler
{

class SFileActivityTableTreeView;

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FFileActivityProfilerTabs
{
	// Tab identifiers
	static const FName FileActivityTableTreeViewTabID;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * Manages the File Activity table, a Timing Insights minor tab listing the file reads and writes in the
 * selected time range. Needs only the "file" trace channel; asset loading data is not involved.
 */
class FFileActivityProfilerManager : public TSharedFromThis<FFileActivityProfilerManager>, public IInsightsComponent
{
public:
	FFileActivityProfilerManager(TSharedRef<FUICommandList> InCommandList);

	virtual ~FFileActivityProfilerManager();

	/** Creates an instance of the File Activity Profiler manager. */
	static TSharedPtr<FFileActivityProfilerManager> CreateInstance();

	/**
	 * @return the global instance of the File Activity Profiler manager.
	 * This is an internal singleton and cannot be used outside TraceInsights.
	 */
	static TSharedPtr<FFileActivityProfilerManager> Get();

	//////////////////////////////////////////////////
	// IInsightsComponent

	virtual void Initialize(IUnrealInsightsModule& InsightsModule) override;
	virtual void Shutdown() override;
	virtual void RegisterMajorTabs(IUnrealInsightsModule& InsightsModule) override;
	virtual void UnregisterMajorTabs() override;
	virtual void OnWindowClosedEvent() override;

	//////////////////////////////////////////////////

	TSharedRef<SDockTab> SpawnTab_FileActivityTableTreeView(const FSpawnTabArgs& Args);
	bool CanSpawnTab_FileActivityTableTreeView(const FSpawnTabArgs& Args);
	void OnFileActivityTableTreeViewTabClosed(TSharedRef<SDockTab> TabBeingClosed);

	//////////////////////////////////////////////////

	bool IsAvailable() { return bIsAvailable; }

	void OnSessionChanged();

private:
	/** Updates this manager, done through FCoreTicker. */
	bool Tick(float DeltaTime);

	void RegisterTimingProfilerLayoutExtensions(FInsightsMajorTabExtender& InOutExtender);

	/** @return true only once the file channel is known to be present and disabled. */
	static bool IsFileChannelDisabled(const TraceServices::IAnalysisSession& Session);

	/** @return true if the tab existed and was closed. */
	bool CloseTab();

private:
	bool bIsInitialized;
	bool bIsAvailable;
	FAvailabilityCheck AvailabilityCheck;

	/** The delegate to be invoked when this manager ticks. */
	FTickerDelegate OnTick;

	/** Handle to the registered OnTick. */
	FTSTicker::FDelegateHandle OnTickHandle;

	/** A shared pointer to the global instance of the File Activity Profiler manager. */
	static TSharedPtr<FFileActivityProfilerManager> Instance;

	TWeakPtr<FTabManager> TimingTabManager;

	TSharedPtr<SFileActivityTableTreeView> FileActivityTableTreeView;
};

} // namespace UE::Insights::FileActivityProfiler
