// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once


#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Stats/Stats.h"
#include "Tickable.h"

enum class EStatFlags : uint8;
struct FStatGroup_STATGROUP_Tickables;
struct TStatIdData;

class FConversationEditor;
class UConversationDatabase;
class UConversationInstance;
class UConversationGraphNode;

class FConversationDebugger : public FTickableGameObject
{
public:
	FConversationDebugger();
	~FConversationDebugger();

	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual bool IsTickableInEditor() const override { return true; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(FConversationEditorTickHelper, STATGROUP_Tickables); }

	/** Refresh the debugging information we are displaying (only when paused, as Tick() updates when running) */
	void Refresh();

	void Setup(UConversationDatabase* InTreeAsset, TSharedRef<class FConversationEditor> InEditorOwner);

	bool IsDebuggerReady() const;
	bool IsDebuggerRunning() const;
	bool IsShowingCurrentState() const;
	int32 GetShownStateIndex() const;

	/** called on the server right before a conversation processes its current node; suspends execution when an enabled breakpoint matches */
	void OnConversationProcessingNode(UConversationInstance* ConversationInstance, bool& bInOutSuspendExecution);
	void OnConversationStarted(UConversationInstance* ConversationInstance);

	void OnBeginPIE(const bool bIsSimulating);
	void OnEndPIE(const bool bIsSimulating);

	/** A breakpoint flag changed on some graph node, from the editor or from script; keeps the active set current during PIE. */
	void OnBreakpointChanged(TNotNull<UConversationGraphNode*> Node);

	static void StopPlaySession();
	static void PausePlaySession();
	static void ResumePlaySession();
	static bool IsPlaySessionPaused();
	static bool IsPlaySessionRunning();
	static bool IsPIESimulating();
	static bool IsPIENotSimulating();

	FString GetDebuggedInstanceDesc() const;
	FString DescribeInstance(UConversationInstance* InstanceToDescribe) const;
	void OnInstanceSelectedInDropdown(UConversationInstance* SelectedInstance);
	void GetMatchingInstances(TArray<UConversationInstance*>& MatchingInstances);

private:

	/** owning editor */
	TWeakPtr<FConversationEditor> EditorOwner;

	/** asset for debugging */
	UConversationDatabase* ConversationDatabase;

	/** conversation instance currently being debugged */
	TWeakObjectPtr<UConversationInstance> DebuggedInstance;

	/** graph nodes currently highlighted (path + current), tracked so we can clear them on the next update */
	TArray<TWeakObjectPtr<UConversationGraphNode>> MarkedGraphNodes;

	/** signature of the debug data UpdateActiveNodeHighlight last painted; repaints are skipped while it matches */
	TWeakObjectPtr<UConversationInstance> LastHighlightInstance;
	uint64 LastHighlightDataVersion = 0;
	FGuid LastHighlightCurrentNodeGuid;
	bool bLastHighlightBreakpointMark = false;

	/** node GUIDs of currently active (enabled) breakpoints, valid while PIE is running */
	TSet<FGuid> ActiveBreakpoints;

	/** all known conversation instances, cached for dropdown list */
	TArray<TWeakObjectPtr<UConversationInstance>> KnownInstances;

	/** cached PIE state */
	uint32 bIsPIEActive : 1;

	/** GUID of the node whose breakpoint the debugged conversation is currently stopped on; invalid when not stopped. */
	FGuid StoppedOnBreakpointNodeGuid;
	
	/** It's possible to hit multiple breakpoints in a single suspension. We need to remember which ones we've hit so far so we don't trigger the same one twice. */ 
	TSet<FGuid> BreakpointsHitDuringSuspension;

	/** conversation instance a breakpoint suspended; resumed from Tick once the play session is unpaused */
	TWeakObjectPtr<UConversationInstance> SuspendedInstance;

	/** highlight the graph node matching the debugged instance's current execution node */
	void UpdateActiveNodeHighlight();

	/** forget the suspended conversation and the breakpoint node it stopped on (does not resume the instance) */
	void ClearSuspensionState();

	/** clear the debugger flags off every graph node we stamped and forget the list */
	void ClearMarkedGraphNodes();

	void GatherConversationsInProgress();

	/** gather the node GUID of every enabled breakpoint in the edited asset's source graphs */
	void CollectBreakpointsFromAsset();
};
