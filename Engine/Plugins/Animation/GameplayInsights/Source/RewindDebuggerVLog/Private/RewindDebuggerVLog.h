// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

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
		/** True on the first dispatch of each game frame only; world shapes and labels land in frame-shared pools rendered by every viewport, so they must be emitted exactly once. */
		bool bEmitWorldShapes = true;
	};

	void AddLogEntries(
		const TArray<TSharedPtr<FDebugObjectInfo>>& Components,
		float StartTime,
		float EndTime,
		const class IVisualLoggerProvider* Provider,
		UCanvas* Canvas,
		const FReplayRenderContext& RenderContext);
	void CollectDebuggedObjectIds(const TArray<TSharedPtr<FDebugObjectInfo>>& Objects);
	void RenderLogEntry(const FVisualLogEntry& Entry, UCanvas* Canvas, const FReplayRenderContext& RenderContext);

	/** Push DebuggedObjectIds into FVisualLogger's immediate-render filter and record the toggle state. */
	void PushSelectionFilterToVisualLogger();

	AVLogRenderingActor* GetRenderingActor();

	TWeakObjectPtr<AVLogRenderingActor> VLogActor;

	TSet<uint64> ObjectsVisited;
	int32 ScreenTextY = 0;

	/** GFrameCounter of the last replay dispatch that emitted world shapes; gates emission to once per game frame across viewports. */
	uint64 LastShapeEmitFrame = MAX_uint64;

	FDelegateHandle DelegateHandle;
	FDelegateHandle ToolMenuRegistrationHandle;
	TStrongObjectPtr<UFont> MonospaceFont;
	TSharedPtr<UE::RewindDebugger::SLogCategoryFilter> LogCategoryFilterWidget;

	TArray<uint64> DebuggedObjectIds;
	TArray<FVisualLogEntry> ImmediateRenderQueue;

	/** Last value of URewindDebuggerVLogSettings::bSelectedObjectsOnly seen by Update; used to detect setting toggles between OnTrackListChanged callbacks. */
	bool LastPushedSelectedObjectsOnly = false;
};
