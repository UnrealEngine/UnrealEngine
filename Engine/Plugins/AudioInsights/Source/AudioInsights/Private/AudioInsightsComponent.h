// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if !WITH_EDITOR
#include "Containers/Ticker.h"
#include "Insights/IUnrealInsightsModule.h"
#include "Math/NumericLimits.h"

#include <atomic>

namespace UE::Audio::Insights
{
	/**
	 * The component that makes Audio Insights available inside Unreal Insights.
	 */
	class FAudioInsightsComponent : public IInsightsComponent, public TSharedFromThis<FAudioInsightsComponent>
	{
	public:
		FAudioInsightsComponent() = default;
		virtual ~FAudioInsightsComponent();

		static TSharedPtr<FAudioInsightsComponent> CreateInstance();

		// IInsightsComponent overrides
		virtual void Initialize(IUnrealInsightsModule& InsightsModule) override;
		virtual void Shutdown() override;
		virtual void RegisterMajorTabs(IUnrealInsightsModule& InsightsModule) override;
		virtual void UnregisterMajorTabs() override;

		// Per-frame cached live session query; may be stale within the frame the session connects, so one-shot latches must use QueryIsLiveSession instead
		bool GetIsLiveSession() const;

		// Uncached live session query, does a synchronous round trip to the trace store
		bool QueryIsLiveSession() const;

		bool IsSessionAnalysisComplete() const;
		bool GetIsEditorTrace() const { return bIsEditorTrace; }

		DECLARE_MULTICAST_DELEGATE(FOnTabSpawn);
		FOnTabSpawn OnTabSpawn;

		DECLARE_MULTICAST_DELEGATE(FOnSessionAnalysisCompleted);
		FOnSessionAnalysisCompleted OnSessionAnalysisCompleted;

	private:
		bool CanSpawnTab(const FSpawnTabArgs& Args) const;
		TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args);

		void OnSessionChangedEvent();
		void OnSessionAnalysisCompletedEvent();

		bool QueryIsAudioTrace() const;

		bool Tick(float DeltaTime);

		mutable std::atomic<bool> bCachedIsLiveSession { false };
		mutable std::atomic<uint64> CachedLiveSessionFrame { MAX_uint64 };

		bool bIsInitialized = false;
		bool bIsEditorTrace = false;
		bool bCanSpawnTab   = false;
		bool bIsAudioTraceCheckDone = false;

		FTickerDelegate OnTick;
		FTSTicker::FDelegateHandle OnTickHandle;

		inline static TSharedPtr<FAudioInsightsComponent> Instance;
	};
} // namespace UE::Audio::Insights
#endif // !WITH_EDITOR