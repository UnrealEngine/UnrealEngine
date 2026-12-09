// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Debug/DebugDrawerHandle.h"
#include "IRewindDebuggerExtension.h"
// Needed for TStrongObjectPtr which requires complete type
#include "Engine/Font.h"

struct FDebugObjectInfo;
struct FVisualLogEntry;
class AVLogRenderingActor;
class IRewindDebugger;
class UCanvas;
class UToolMenu;

namespace UE::TraceBasedDebuggers
{
struct FRecordingControls;
}

namespace UE::RewindDebugger
{
struct FDebuggerRecordingControls;
class SLogCategoryFilter;
}

/** Rewind debugger extension for Visual Logger support */
class FRewindDebuggerVLog : public IRewindDebuggerExtension
{
public:
	void OnShowDebugInfo(UCanvas* Canvas, APlayerController* Player);
	virtual ~FRewindDebuggerVLog();

	virtual FString GetName() override
	{
		return TEXT("FRewindDebuggerVLog");
	}

	void Initialize();
	static void ToggleCategory(const FName& Category);
	static bool IsCategoryActive(const FName& Category);

protected:
	virtual void Update(float DeltaTime, IRewindDebugger* RewindDebugger) override;
	virtual void OnTrackListChanged(IRewindDebugger* RewindDebugger) override;

private:
	/** Frame-constant state for one OnShowDebugInfo replay dispatch, resolved once instead of per rendered entry. */
	struct FReplayRenderContext
	{
		UWorld* World = nullptr;
		UFont* DefaultFont = nullptr;
		UFont* MonospaceFont = nullptr;
		bool bUseVLogActor = false;
		bool bRenderLogLines = false;
		/**
		 * True on the first dispatch of each game frame only.
		 * World shapes and labels land in frame-shared pools rendered by every viewport, so they must be emitted exactly once.
		 */
		bool bEmitWorldShapes = true;
	};

	void AddLogEntries(
		const TArray<TSharedPtr<FDebugObjectInfo>>& Components,
		float StartTime,
		float EndTime,
		const class IVisualLoggerProvider* Provider,
		UCanvas* Canvas,
		const FReplayRenderContext& RenderContext);

	/**
	 * Renders the timelines of the redirect owners the tracked objects resolve to (see RedirectedOwnerIds).
	 * Shares ObjectsVisited with AddLogEntries, so an owner that is itself tracked is not rendered twice.
	 */
	void AddRedirectedOwnerLogEntries(
		float StartTime,
		float EndTime,
		const class IVisualLoggerProvider* Provider,
		UCanvas* Canvas,
		const FReplayRenderContext& RenderContext);

	void CollectDebuggedObjectIds(const TArray<TSharedPtr<FDebugObjectInfo>>& Objects);
	void RenderLogEntry(const FVisualLogEntry& Entry, UCanvas* Canvas, const FReplayRenderContext& RenderContext);

	/**
	 * Push DebuggedObjectIds into FVisualLogger's immediate-render filter and record the toggle state.
	 * Rebuilds RedirectedOwnerIds, which is resolved per selection rather than per frame.
	 */
	void PushSelectionFilterToVisualLogger();

	/**
	 * Resolves each tracked object's owner into RedirectedOwnerIds, so entries filed on an owner are still reachable from the object selected.
	 * Two passes: recorded pawn possession, which works when replaying a trace file, and the live REDIRECT_OBJECT_TO_VLOG chain, which needs the objects in memory.
	 * An owner already in DebuggedObjectIds is left out.
	 * Clears the list when URewindDebuggerVLogSettings::bSelectedObjectsOnly is off.
	 */
	void CollectRedirectedOwnerIds();

	AVLogRenderingActor* GetRenderingActor();

	TWeakObjectPtr<AVLogRenderingActor> VLogActor;

	TSet<uint64> ObjectsVisited;
	int32 ScreenTextY = 0;

	/** GFrameCounter of the last replay dispatch that emitted world shapes; gates emission to once per game frame across viewports. */
	uint64 LastShapeEmitFrame = MAX_uint64;

	FDebugDrawerHandle DelegateHandle;
	FDelegateHandle ToolMenuRegistrationHandle;
	TStrongObjectPtr<UFont> MonospaceFont;
	TSharedPtr<UE::RewindDebugger::SLogCategoryFilter> LogCategoryFilterWidget;

	TArray<uint64> DebuggedObjectIds;

	/**
	 * Trace ids of the owners DebuggedObjectIds resolve to, excluding any that are already tracked.
	 * Entries are recorded under their owner's terminal redirect owner, so selecting a pawn has to query its controller's timeline to find what the pawn logged.
	 * Pawn-to-controller ownership comes from recorded possession; other redirects (component to actor, sense to perception system) are walked from live objects only.
	 */
	TArray<uint64> RedirectedOwnerIds;

	TArray<FVisualLogEntry> ImmediateRenderQueue;

	/** Last value of URewindDebuggerVLogSettings::bSelectedObjectsOnly seen by Update; used to detect setting toggles between OnTrackListChanged callbacks. */
	bool LastPushedSelectedObjectsOnly = false;
};
