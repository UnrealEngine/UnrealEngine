// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/ContainerAllocationPolicies.h" // for FDefaultSetAllocator
#include "Containers/Map.h"
#include "Misc/Crc.h" // for TStringPointerMapKeyFuncs_DEPRECATED
#include "Templates/SharedPointer.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/InsightsSettings.h"
#include "Insights/ITimingViewExtender.h"

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::Insights::TimingProfiler
{

class FCpuTimingTrack;
class FGpuTimingTrack;
class FGpuQueueTimingTrack;
class FGpuQueueWorkTimingTrack;
class FVerseTimingTrack;
class STimingView;

////////////////////////////////////////////////////////////////////////////////////////////////////

class FThreadTimingSharedState : public Timing::ITimingViewExtender, public TSharedFromThis<FThreadTimingSharedState>
{
private:
	struct FThreadGroup
	{
		const TCHAR* Name; /**< The thread group name; pointer to string owned by ThreadProvider. */
		uint32 NumTimelines; /**< Number of thread timelines associated with this group. */
		int32 Order; //**< Order index used for sorting. Inherited from last thread timeline associated with this group. **/

		int32 GetOrder() const { return Order; }
	};

	class IThreadSharedStateSetting
	{
	public:
		virtual ~IThreadSharedStateSetting() {}
		
		virtual bool IsTimingViewCpuThreadGroupVisible(const TCHAR* GroupName) const = 0;
		virtual bool HasTimingViewCpuThreadGroupVisibility(const TCHAR* GroupName) const = 0;
		virtual void AddTimingViewCpuThreadGroupVisibility(const TCHAR* GroupName, bool InValue) = 0;
		virtual void RemoveTimingViewCpuThreadGroup(const TCHAR* GroupName) = 0;

		virtual bool IsTimingViewToggleOptionEnabled(const TCHAR* Key) const = 0;
		virtual bool HasTimingViewToggleOption(const TCHAR* Key) const = 0;
		virtual void AddTimingViewToggleOption(const TCHAR* Key, bool InValue) = 0;

		virtual void Reset() = 0;
	};

	class FThreadSharedStatePersistentSettings : public IThreadSharedStateSetting
	{
	public:
		FThreadSharedStatePersistentSettings(const FName& InProfiler) : Profiler(InProfiler)
		{
			GetInsightsSettings().CreateIfNotExistProfilerTimingViewTrackSettings(Profiler);
		}

		FName Profiler;

		virtual bool IsTimingViewCpuThreadGroupVisible(const TCHAR* GroupName) const override { return GetInsightsSettings().IsTimingViewCpuThreadGroupVisible(GroupName, Profiler); }
		virtual bool HasTimingViewCpuThreadGroupVisibility(const TCHAR* GroupName) const override { return GetInsightsSettings().HasTimingViewCpuThreadGroupVisibility(GroupName, Profiler); }
		virtual void AddTimingViewCpuThreadGroupVisibility(const TCHAR* GroupName, bool InValue) override { return GetInsightsSettings().AddAndSaveTimingViewCpuThreadGroupVisibility(GroupName, InValue, Profiler); }
		virtual void RemoveTimingViewCpuThreadGroup(const TCHAR* GroupName) override { return GetInsightsSettings().RemoveAndSaveTimingViewCpuThreadGroup(GroupName, Profiler); }

		virtual bool IsTimingViewToggleOptionEnabled(const TCHAR* Key) const override { return GetInsightsSettings().IsTimingViewToggleOptionEnabled(Key, Profiler); }
		virtual bool HasTimingViewToggleOption(const TCHAR* Key) const override { return GetInsightsSettings().HasTimingViewToggleOption(Key, Profiler); }
		virtual void AddTimingViewToggleOption(const TCHAR* Key, bool InValue) override { return GetInsightsSettings().AddAndSaveTimingViewToggleOption(Key, InValue, Profiler); }

		virtual void Reset() override { GetInsightsSettings().ResetAllProfilerTimingViewTrackSettings(Profiler); }
		
		FInsightsSettings& GetInsightsSettings() { return UE::Insights::FInsightsManager::Get()->GetSettings(); }
		const FInsightsSettings& GetInsightsSettings() const { return UE::Insights::FInsightsManager::Get()->GetSettings(); }
	};

	class FThreadSharedStateLocalSettings : public IThreadSharedStateSetting
	{
	public:
		virtual bool IsTimingViewCpuThreadGroupVisible(const TCHAR* GroupName) const override { return HasTimingViewCpuThreadGroupVisibility(GroupName) ? *TimingViewShowCpuThreadGroups.Find(GroupName) : false; }
		virtual bool HasTimingViewCpuThreadGroupVisibility(const TCHAR* GroupName) const override { return TimingViewShowCpuThreadGroups.Contains(GroupName); }
		virtual void AddTimingViewCpuThreadGroupVisibility(const TCHAR* GroupName, bool InValue) override { TimingViewShowCpuThreadGroups.Add(GroupName, InValue); }
		virtual void RemoveTimingViewCpuThreadGroup(const TCHAR* GroupName) override { if (HasTimingViewCpuThreadGroupVisibility(GroupName)) { TimingViewShowCpuThreadGroups.Remove(GroupName); } }

		virtual bool IsTimingViewToggleOptionEnabled(const TCHAR* Key) const override { return HasTimingViewToggleOption(Key) ? *TimingViewShowToggleOptions.Find(Key) : false; }
		virtual bool HasTimingViewToggleOption(const TCHAR* Key) const override { return TimingViewShowToggleOptions.Contains(Key); }
		virtual void AddTimingViewToggleOption(const TCHAR* Key, bool InValue) override { TimingViewShowToggleOptions.Add(Key, InValue); }

		virtual void Reset() override { TimingViewShowToggleOptions.Reset(); TimingViewShowCpuThreadGroups.Reset(); }

	private:
		TMap<FString, bool> TimingViewShowToggleOptions;
		TMap<FString, bool> TimingViewShowCpuThreadGroups;
	};

public:
	explicit FThreadTimingSharedState(STimingView* InTimingView);
	virtual ~FThreadTimingSharedState() override = default;

	TSharedPtr<FGpuTimingTrack> GetOldGpu1Track() { return OldGpu1Track; }
	TSharedPtr<FGpuTimingTrack> GetOldGpu2Track() { return OldGpu2Track; }
	TSharedPtr<FGpuQueueTimingTrack> GetGpuTrack(uint32 InQueueId);
	TSharedPtr<FVerseTimingTrack> GetVerseSamplingTrack() { return VerseSamplingTrack; }
	TSharedPtr<FCpuTimingTrack> GetCpuTrack(uint32 InThreadId);
	const TMap<uint32, TSharedPtr<FCpuTimingTrack>> GetAllCpuTracks() { return CpuTracks; }

	bool IsOldGpu1TrackVisible() const;
	bool IsOldGpu2TrackVisible() const;
	bool IsAnyGpuTrackVisible() const;
	bool IsGpuTrackVisible(uint32 InQueueId) const;
	bool IsVerseSamplingTrackVisible() const;
	bool IsCpuTrackVisible(uint32 InThreadId) const;

	void GetVisibleGpuQueues(TSet<uint32>& OutSet) const;
	void GetVisibleCpuThreads(TSet<uint32>& OutSet) const;
	void GetVisibleTimelineIndexes(TSet<uint32>& OutSet) const;

	//////////////////////////////////////////////////
	// ITimingViewExtender interface

	virtual void OnBeginSession(Timing::ITimingViewSession& InSession) override;
	virtual void OnEndSession(Timing::ITimingViewSession& InSession) override;
	virtual void Tick(Timing::ITimingViewSession& InSession, const TraceServices::IAnalysisSession& InAnalysisSession) override;
	virtual void ExtendGpuTracksFilterMenu(Timing::ITimingViewSession& InSession, FMenuBuilder& InMenuBuilder) override;
	virtual void ExtendCpuTracksFilterMenu(Timing::ITimingViewSession& InSession, FMenuBuilder& InMenuBuilder) override;

	//////////////////////////////////////////////////

	void BindCommands();

	void ResetToDefaultValues();

	bool IsAllGpuTracksToggleOn() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowAllGpuTracks); }
	void SetAllGpuTracksToggle(bool bOnOff);
	void ShowAllGpuTracks() { SetAllGpuTracksToggle(true); }
	void HideAllGpuTracks() { SetAllGpuTracksToggle(false); }
	void ShowHideAllGpuTracks() { SetAllGpuTracksToggle(!IsAllGpuTracksToggleOn()); }

	bool IsAllVerseTracksToggleOn() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowAllVerseTracks); }
	void SetAllVerseTracksToggle(bool bOnOff);
	void ShowAllVerseTracks() { SetAllVerseTracksToggle(true); }
	void HideAllVerseTracks() { SetAllVerseTracksToggle(false); }
	void ShowHideAllVerseTracks() { SetAllVerseTracksToggle(!IsAllVerseTracksToggleOn()); }

	bool IsAllCpuTracksToggleOn() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowAllCpuTracks); }
	void SetAllCpuTracksToggle(bool bOnOff);
	void ShowAllCpuTracks() { SetAllCpuTracksToggle(true); }
	void HideAllCpuTracks() { SetAllCpuTracksToggle(false); }
	void ShowHideAllCpuTracks() { SetAllCpuTracksToggle(!IsAllCpuTracksToggleOn()); }

	bool AreOverlaysVisibleInGpuQueueTracks() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuWorkOverlays); }
	bool AreExtendedLinesVisibleInGpuQueueTracks() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuWorkExtendedLines); }

	bool AreGpuWorkTracksVisible() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuWorkTracks); }
	void SetGpuWorkTracksVisibility(bool bOnOff);

	bool AreGpuFencesTracksVisible() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuFencesTracks); }
	void SetGpuFencesTracksVisibility(bool bOnOff);

	bool AreGpuFencesExtendedLinesVisible() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuFencesExtendedLines); }
	bool AreGpuFenceRelationsVisible() const { return Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuFencesRelations); }

	TSharedPtr<const ITimingEvent> FindMaxEventInstance(uint32 TimerId, double StartTime, double EndTime);
	TSharedPtr<const ITimingEvent> FindMinEventInstance(uint32 TimerId, double StartTime, double EndTime);

private:
	void CreateThreadGroupsMenu(FMenuBuilder& MenuBuilder);

	bool ToggleTrackVisibilityByGroup_IsChecked(const TCHAR* InGroupName) const;
	void ToggleTrackVisibilityByGroup_Execute(const TCHAR* InGroupName);
	void ToggleOptionState(const TCHAR* CommandName);

	void Command_ShowGpuWorkTracks_Execute() { SetGpuWorkTracksVisibility(!Settings->IsTimingViewToggleOptionEnabled(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuWorkTracks)); }
	bool Command_ShowGpuWorkTracks_CanExecute() { return GpuTracks.Num() > 0; }
	bool Command_ShowGpuWorkTracks_IsChecked() { return AreGpuWorkTracksVisible(); }

	void Command_ShowGpuWorkOverlays_Execute() { ToggleOptionState(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuWorkOverlays); }
	bool Command_ShowGpuWorkOverlays_CanExecute() { return AreGpuWorkTracksVisible() && GpuTracks.Num() > 0; }
	bool Command_ShowGpuWorkOverlays_IsChecked() { return AreOverlaysVisibleInGpuQueueTracks(); }

	void Command_ShowGpuWorkExtendedLines_Execute() { ToggleOptionState(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuWorkExtendedLines); }
	bool Command_ShowGpuWorkExtendedLines_CanExecute() { return AreGpuWorkTracksVisible() && GpuTracks.Num() > 0; }
	bool Command_ShowGpuWorkExtendedLines_IsChecked() { return AreExtendedLinesVisibleInGpuQueueTracks(); }

	void Command_ShowGpuFencesExtendedLines_Execute() { ToggleOptionState(FInsightsSettings::FTimingViewTrackSettings::Option_ShowGpuFencesExtendedLines); }
	bool Command_ShowGpuFencesExtendedLines_CanExecute() { return AreGpuFencesTracksVisible() && GpuTracks.Num() > 0; }
	bool Command_ShowGpuFencesExtendedLines_IsChecked() { return AreGpuFencesExtendedLinesVisible(); }

	void Command_ShowGpuFencesRelations_Execute();
	bool Command_ShowGpuFencesRelations_CanExecute() { return GpuTracks.Num() > 0; }
	bool Command_ShowGpuFencesRelations_IsChecked() { return AreGpuFenceRelationsVisible(); }

	void Command_ShowGpuFencesTracks_Execute();
	bool Command_ShowGpuFencesTracks_CanExecute() { return GpuTracks.Num() > 0; }
	bool Command_ShowGpuFencesTracks_IsChecked() { return AreGpuFencesTracksVisible(); }

	void AddGpuWorkChildTracks();
	void RemoveGpuWorkChildTracks();

	void AddGpuFencesChildTracks();
	void RemoveGpuFencesChildTracks();

	void OnTimingEventSelected(TSharedPtr<const ITimingEvent> InSelectedEvent);

private:
	STimingView* TimingView = nullptr;

	TSharedPtr<FGpuTimingTrack> OldGpu1Track;
	TSharedPtr<FGpuTimingTrack> OldGpu2Track;

	/** Maps GPU queue id to track pointer. */
	TMap<uint32, TSharedPtr<FGpuQueueTimingTrack>> GpuTracks;

	TSharedPtr<FVerseTimingTrack> VerseSamplingTrack;

	/** Maps CPU thread id to track pointer. */
	TMap<uint32, TSharedPtr<FCpuTimingTrack>> CpuTracks;

	/** Maps thread group name to thread group info. */
	TMap<const TCHAR*, FThreadGroup, FDefaultSetAllocator, TStringPointerMapKeyFuncs_DEPRECATED<const TCHAR*, FThreadGroup>> ThreadGroups;

	uint64 TimingProfilerTimelineCount = 0;
	uint64 LoadTimeProfilerTimelineCount = 0;

	TSharedRef<IThreadSharedStateSetting> Settings;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
