// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConversationDebugger.h"

#include "CommonConversationRuntimeLogging.h"
#include "ConversationDatabase.h"
#include "ConversationDelegates.h"
#include "ConversationEditor.h"
#include "ConversationGraphNode.h"
#include "ConversationGraphUtils.h"
#include "ConversationInstance.h"
#include "ConversationTypes.h"
#include "EdGraph/EdGraph.h"
#include "Editor/EditorEngineDelegates.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "UObject/UObjectIterator.h"
#include "UnrealEdGlobals.h"

FConversationDebugger::FConversationDebugger()
{
	ConversationDatabase = NULL;
	bIsPIEActive = false;

	UE::Editor::PIE::OnBegin.AddRaw(this, &FConversationDebugger::OnBeginPIE);
	UE::Editor::PIE::OnEnd.AddRaw(this, &FConversationDebugger::OnEndPIE);

#if USE_CONVERSATION_DEBUGGER
	UConversationInstance::ActiveDebuggerCounter++;
#endif
}

FConversationDebugger::~FConversationDebugger()
{
	UE::Editor::PIE::OnBegin.RemoveAll(this);
	UE::Editor::PIE::OnEnd.RemoveAll(this);
	UE::ConversationGraph::OnBreakpointChanged().RemoveAll(this);

#if USE_CONVERSATION_DEBUGGER
	FConversationDelegates::OnConversationStarted.RemoveAll(this);
	FConversationDelegates::OnConversationProcessingNode.RemoveAll(this);

	UConversationInstance::ActiveDebuggerCounter--;
#endif

	if (UConversationInstance* InstanceToResume = SuspendedInstance.Get())
	{
		InstanceToResume->DebuggerResumeSuspendedNode();
	}

	// Unstamp any nodes we highlighted: the flags live on the asset's persistent graph nodes, and a
	// future debugger for this asset starts with an empty MarkedGraphNodes list so it can't clear them.
	ClearMarkedGraphNodes();
}

void FConversationDebugger::Setup(UConversationDatabase* InTreeAsset, TSharedRef<FConversationEditor> InEditorOwner)
{
	EditorOwner = InEditorOwner;
	ConversationDatabase = InTreeAsset;
	ActiveBreakpoints.Reset();
	KnownInstances.Reset();
	UE::ConversationGraph::OnBreakpointChanged().RemoveAll(this);
	UE::ConversationGraph::OnBreakpointChanged().AddRaw(this, &FConversationDebugger::OnBreakpointChanged);

#if USE_CONVERSATION_DEBUGGER
	if (IsPIESimulating())
	{
		OnBeginPIE(GEditor->bIsSimulatingInEditor);

		Refresh();
	}
#endif
}

void FConversationDebugger::Refresh()
{
	UpdateActiveNodeHighlight();
}

void FConversationDebugger::Tick(float DeltaTime)
{
	if (ConversationDatabase == NULL || IsPlaySessionPaused())
	{
		return;
	}

	// The play session has been resumed while a conversation is still halted on one of our breakpoints then continue
	if (UConversationInstance* InstanceToResume = SuspendedInstance.Get())
	{
		InstanceToResume->DebuggerResumeSuspendedNode();

		// It's possible to hit a second breakpoint during DebuggerResumeSuspendedNode(), in which case we don't want to clear the (new) state.
		if (!InstanceToResume->IsSuspendedByDebugger())
		{
			ClearSuspensionState();
		}
	}
	else if (SuspendedInstance.IsStale())
	{
		ClearSuspensionState();
	}

	// Keep the active-node highlight tracking the debugged conversation as it advances.
	UpdateActiveNodeHighlight();
}

bool FConversationDebugger::IsTickable() const
{
	return IsDebuggerReady();
}

void FConversationDebugger::OnBeginPIE(const bool bIsSimulating)
{
	bIsPIEActive = true;
	if(EditorOwner.IsValid())
	{
		TSharedPtr<FConversationEditor> EditorOwnerPtr = EditorOwner.Pin();
		EditorOwnerPtr->RegenerateMenusAndToolbars();
	}

	ActiveBreakpoints.Reset();
	CollectBreakpointsFromAsset();

	ClearSuspensionState();

	GatherConversationsInProgress();

#if USE_CONVERSATION_DEBUGGER
	// remove these delegates first as we can get multiple calls to OnBeginPIE()
	FConversationDelegates::OnConversationStarted.RemoveAll(this);
	FConversationDelegates::OnConversationProcessingNode.RemoveAll(this);

	FConversationDelegates::OnConversationStarted.AddRaw(this, &FConversationDebugger::OnConversationStarted);
	FConversationDelegates::OnConversationProcessingNode.AddRaw(this, &FConversationDebugger::OnConversationProcessingNode);
#endif
}

void FConversationDebugger::OnEndPIE(const bool bIsSimulating)
{
	bIsPIEActive = false;
	if(EditorOwner.IsValid())
	{
		EditorOwner.Pin()->RegenerateMenusAndToolbars();
	}

#if USE_CONVERSATION_DEBUGGER
	FConversationDelegates::OnConversationStarted.RemoveAll(this);
	FConversationDelegates::OnConversationProcessingNode.RemoveAll(this);
#endif

	ActiveBreakpoints.Reset();

	ClearSuspensionState();

	DebuggedInstance.Reset();
	UpdateActiveNodeHighlight();
}

void FConversationDebugger::OnConversationStarted(UConversationInstance* ConversationInstance)
{
	KnownInstances.AddUnique(ConversationInstance);
}

void FConversationDebugger::OnConversationProcessingNode(UConversationInstance* ConversationInstance, bool& bInOutSuspendExecution)
{
	if (ConversationInstance == nullptr || ConversationDatabase == nullptr || ActiveBreakpoints.Num() == 0)
	{
		return;
	}

	const bool bIsSuspendedInstance = (ConversationInstance == SuspendedInstance.Get());

	FGuid FoundBreakpointedNodeGuid;
	{
		// Find the first node breakpoint hit that hasn't been hit already this suspension
		
		auto CheckNodeBreakpointed = [this, bIsSuspendedInstance, &FoundBreakpointedNodeGuid](const FGuid& Guid)
			{
				if (!FoundBreakpointedNodeGuid.IsValid() && ActiveBreakpoints.Contains(Guid))
				{
					if (!bIsSuspendedInstance || !BreakpointsHitDuringSuspension.Contains(Guid))
					{
						FoundBreakpointedNodeGuid = Guid;
					}
				}
			};

		for (const FConversationNodeHandle& TraversedHandle : ConversationInstance->GetCurrentDebugTraversedNodes())
		{
			CheckNodeBreakpointed(TraversedHandle.NodeGUID);
		}
		CheckNodeBreakpointed(ConversationInstance->GetCurrentNodeHandle().NodeGUID);
	}

	if (!FoundBreakpointedNodeGuid.IsValid())
	{
		if (bIsSuspendedInstance)
		{
			StoppedOnBreakpointNodeGuid.Invalidate();
			BreakpointsHitDuringSuspension.Reset();
		}
		return;
	}

	// If this is hit there's two instances hitting a breakpoint on the same frame so we just ignore the second.
	if (UConversationInstance* AlreadySuspended = SuspendedInstance.Get())
	{
		if (AlreadySuspended != ConversationInstance && AlreadySuspended->IsSuspendedByDebugger())
		{
			UE_LOGF(LogCommonConversationRuntime, Log, "Conversation %ls hit breakpoint node %ls but conversation %ls is already suspended on a breakpoint this frame; ignoring the second breakpoint",
				*ConversationInstance->GetName(), *FoundBreakpointedNodeGuid.ToString(), *AlreadySuspended->GetName());
			return;
		}
	}

	// Breakpoint hit: suspend the conversation on this node (before its side effects run) and pause the play session.
	// Tick() resumes the conversation once the session is unpaused.
	bInOutSuspendExecution = true;
	SuspendedInstance = ConversationInstance;
	StoppedOnBreakpointNodeGuid = FoundBreakpointedNodeGuid;
	BreakpointsHitDuringSuspension.Add(FoundBreakpointedNodeGuid);
	DebuggedInstance = ConversationInstance;

	UpdateActiveNodeHighlight();

	if (TSharedPtr<FConversationEditor> EditorOwnerPtr = EditorOwner.Pin())
	{
		EditorOwnerPtr->FocusWindow(ConversationDatabase);

		if (UEdGraphNode* GraphNode = ConversationDatabase->GetSourceGraphNodeFromGuid(FoundBreakpointedNodeGuid))
		{
			EditorOwnerPtr->JumpToNode(GraphNode);
		}
	}

	PausePlaySession();
}

void FConversationDebugger::ClearSuspensionState()
{
	SuspendedInstance.Reset();
	StoppedOnBreakpointNodeGuid.Invalidate();
	BreakpointsHitDuringSuspension.Reset();
}

void FConversationDebugger::ClearMarkedGraphNodes()
{
	for (TWeakObjectPtr<UConversationGraphNode>& MarkedNodePtr : MarkedGraphNodes)
	{
		if (UConversationGraphNode* MarkedNode = MarkedNodePtr.Get())
		{
			MarkedNode->bDebuggerMarkPathActive = false;
			MarkedNode->bDebuggerMarkCurrentlyActive = false;
			MarkedNode->bDebuggerMarkBreakpointTrigger = false;
			MarkedNode->DebuggerSuspendedInstance.Reset();
			MarkedNode->bDebuggerHasRequirementResult = false;
		}
	}
	MarkedGraphNodes.Reset();
}

void FConversationDebugger::CollectBreakpointsFromAsset()
{
	if (ConversationDatabase == nullptr)
	{
		return;
	}

	// The graph node's NodeGuid is also the compiled runtime node's GUID (see FConversationCompiler),
	// so it can be compared directly against a running instance's current node handle.
	for (const TObjectPtr<UEdGraph>& SourceGraph : ConversationDatabase->GetSourceGraphs())
	{
		if (SourceGraph == nullptr)
		{
			continue;
		}

		for (UEdGraphNode* GraphNode : SourceGraph->Nodes)
		{
			UConversationGraphNode* ConversationNode = Cast<UConversationGraphNode>(GraphNode);
			if (ConversationNode && UE::ConversationGraph::HasEnabledBreakpoint(*ConversationNode))
			{
				ActiveBreakpoints.Add(ConversationNode->NodeGuid);
			}
		}
	}
}

namespace UE::ConversationEditor::Private
{
	/** The world conversations run in while playing: the dedicated server's PIE world, else the first PIE world. */
	UWorld* FindPlayWorld()
	{
		UWorld* PlayWorld = nullptr;
		for (const FWorldContext& PieContext : GEditor->GetWorldContexts())
		{
			if (PieContext.WorldType == EWorldType::PIE && PieContext.World() != nullptr)
			{
				if (PieContext.RunAsDedicated)
				{
					return PieContext.World();
				}
				if (!PlayWorld)
				{
					PlayWorld = PieContext.World();
				}
			}
		}
		return PlayWorld;
	}
}

void FConversationDebugger::GatherConversationsInProgress()
{
	UWorld* PlayWorld = UE::ConversationEditor::Private::FindPlayWorld();
	if (PlayWorld == nullptr)
	{
		return;
	}

	for (TObjectIterator<UConversationInstance> It; It; ++It)
	{
		UConversationInstance* Instance = *It;
		if (Instance && !Instance->HasAnyFlags(RF_ClassDefaultObject) && Instance->GetWorld() == PlayWorld)
		{
			KnownInstances.AddUnique(Instance);
		}
	}
}

bool FConversationDebugger::IsDebuggerReady() const
{
#if USE_CONVERSATION_DEBUGGER
	return bIsPIEActive;
#else
	return false;
#endif
	
}

bool FConversationDebugger::IsDebuggerRunning() const
{
	return DebuggedInstance.IsValid();
}

void FConversationDebugger::UpdateActiveNodeHighlight()
{
	UConversationInstance* Instance = DebuggedInstance.Get();

	// Skip the rebuild while nothing that feeds the highlight has changed since the last paint.
	const uint64 DataVersion = Instance ? Instance->GetDebugDataVersion() : 0;
	const FGuid CurrentNodeGuid = Instance ? Instance->GetCurrentNodeHandle().NodeGUID : FGuid();
	const bool bMarkBreakpointTrigger = Instance && Instance == SuspendedInstance.Get() && StoppedOnBreakpointNodeGuid.IsValid();
	if (DebuggedInstance == LastHighlightInstance &&
		DataVersion == LastHighlightDataVersion &&
		CurrentNodeGuid == LastHighlightCurrentNodeGuid &&
		bMarkBreakpointTrigger == bLastHighlightBreakpointMark)
	{
		return;
	}

	LastHighlightInstance = DebuggedInstance;
	LastHighlightDataVersion = DataVersion;
	LastHighlightCurrentNodeGuid = CurrentNodeGuid;
	bLastHighlightBreakpointMark = bMarkBreakpointTrigger;

	ClearMarkedGraphNodes();

	if (Instance == nullptr || ConversationDatabase == nullptr)
	{
		return;
	}

	const TSet<FGuid>& VisitedNodeGuids = Instance->GetVisitedNodeGuids();

	// Stamp the recorded pass/fail result onto each requirement subnode of a task graph node.
	const TMap<TWeakObjectPtr<const UConversationNode>, EConversationRequirementResult>& RequirementResults = Instance->GetRequirementResults();
	auto ApplyRequirementResults = [this, &RequirementResults](UConversationGraphNode* TaskGraphNode)
	{
		for (UAIGraphNode* SubNode : TaskGraphNode->SubNodes)
		{
			if (UConversationGraphNode* SubGraphNode = Cast<UConversationGraphNode>(SubNode))
			{
				const UConversationNode* RuntimeNode = SubGraphNode->GetRuntimeNode<UConversationNode>();
				if (const EConversationRequirementResult* Result = RequirementResults.Find(RuntimeNode))
				{
					SubGraphNode->bDebuggerHasRequirementResult = true;
					SubGraphNode->DebuggerRequirementResult = *Result;
					MarkedGraphNodes.Add(SubGraphNode);
				}
			}
		}
	};

	for (const TObjectPtr<UEdGraph>& SourceGraph : ConversationDatabase->GetSourceGraphs())
	{
		if (SourceGraph == nullptr)
		{
			continue;
		}

		for (UEdGraphNode* GraphNode : SourceGraph->Nodes)
		{
			UConversationGraphNode* ConversationNode = Cast<UConversationGraphNode>(GraphNode);
			if (ConversationNode == nullptr)
			{
				continue;
			}

			bool bMarked = false;

			// Nodes on the conversation's recorded path are drawn white.
			if (VisitedNodeGuids.Contains(ConversationNode->NodeGuid))
			{
				ConversationNode->bDebuggerMarkPathActive = true;
				bMarked = true;
			}

			// The node the conversation is currently sitting on takes the "current" (yellow) highlight.
			if (CurrentNodeGuid.IsValid() && ConversationNode->NodeGuid == CurrentNodeGuid)
			{
				ConversationNode->bDebuggerMarkCurrentlyActive = true;
				bMarked = true;
			}

			// While stopped on a breakpoint, mark the node that triggered it so the graph shows the hit pointer.
			// The suspended instance is stored on the node so the widget can hide the pointer once it resumes.
			if (bMarkBreakpointTrigger && ConversationNode->NodeGuid == StoppedOnBreakpointNodeGuid)
			{
				ConversationNode->bDebuggerMarkBreakpointTrigger = true;
				ConversationNode->DebuggerSuspendedInstance = Instance;
				bMarked = true;
			}

			if (bMarked)
			{
				MarkedGraphNodes.Add(ConversationNode);
				ApplyRequirementResults(ConversationNode);
			}
		}
	}
}

bool FConversationDebugger::IsShowingCurrentState() const
{
	return false;
}

int32 FConversationDebugger::GetShownStateIndex() const
{
	return 0;
}

static void ForEachGameWorld(const TFunction<void(UWorld*)>& Func)
{
	for (const FWorldContext& PieContext : GUnrealEd->GetWorldContexts())
	{
		UWorld* PlayWorld = PieContext.World();
		if (PlayWorld && PlayWorld->IsGameWorld())
		{
			Func(PlayWorld);
		}
	}
}

static bool AreAllGameWorldPaused()
{
	bool bPaused = true;
	ForEachGameWorld([&](UWorld* World)
	{
		bPaused = bPaused && World->bDebugPauseExecution;
	});
	return bPaused;
}

void FConversationDebugger::StopPlaySession()
{
	if (GUnrealEd->PlayWorld)
	{
		GEditor->RequestEndPlayMap();

		// @TODO: we need a unified flow to leave debugging mode from the different debuggers to prevent strong coupling between modules.
		// Each debugger (Blueprint & BehaviorTree for now) could then take the appropriate actions to resume the session.
		if (FSlateApplication::Get().InKismetDebuggingMode())
		{
			FSlateApplication::Get().LeaveDebuggingMode();
		}
	}
}

void FConversationDebugger::PausePlaySession()
{
	if (GUnrealEd->SetPIEWorldsPaused(true))
	{
		GUnrealEd->PlaySessionPaused();
	}
}

void FConversationDebugger::ResumePlaySession()
{
	if (GUnrealEd->SetPIEWorldsPaused(false))
	{
		// @TODO: we need a unified flow to leave debugging mode from the different debuggers to prevent strong coupling between modules.
		// Each debugger (Blueprint & BehaviorTree for now) could then take the appropriate actions to resume the session.
		if (FSlateApplication::Get().InKismetDebuggingMode())
		{
			FSlateApplication::Get().LeaveDebuggingMode();
		}

		GUnrealEd->PlaySessionResumed();
	}
}

bool FConversationDebugger::IsPlaySessionPaused()
{
	return AreAllGameWorldPaused();
}

bool FConversationDebugger::IsPlaySessionRunning()
{
	return !AreAllGameWorldPaused();
}

bool FConversationDebugger::IsPIESimulating()
{
	return GEditor->bIsSimulatingInEditor || GEditor->PlayWorld;
}

bool FConversationDebugger::IsPIENotSimulating()
{
	return !GEditor->bIsSimulatingInEditor && (GEditor->PlayWorld == NULL);
}

void FConversationDebugger::OnBreakpointChanged(TNotNull<UConversationGraphNode*> Node)
{
	// Keeps breakpoints flipped during PIE live; outside PIE the set is rebuilt from the asset on the next OnBeginPIE anyway.
	if (!IsDebuggerReady() || !ConversationDatabase || Node->GetTypedOuter<UConversationDatabase>() != ConversationDatabase)
	{
		return;
	}
	if (UE::ConversationGraph::HasEnabledBreakpoint(*Node))
	{
		ActiveBreakpoints.Add(Node->NodeGuid);
	}
	else
	{
		ActiveBreakpoints.Remove(Node->NodeGuid);
	}
}

FString FConversationDebugger::GetDebuggedInstanceDesc() const
{
	UConversationInstance* Instance = DebuggedInstance.Get();
	return Instance ? DescribeInstance(Instance) :
		NSLOCTEXT("BlueprintEditor", "DebugActorNothingSelected", "No debug object selected").ToString();
}

void FConversationDebugger::OnInstanceSelectedInDropdown(UConversationInstance* SelectedInstance)
{
	DebuggedInstance = SelectedInstance;
	Refresh();
}

void FConversationDebugger::GetMatchingInstances(TArray<UConversationInstance*>& MatchingInstances)
{
	if (!ConversationDatabase)
	{
		return;
	}

 	for (int32 Index = KnownInstances.Num() - 1; Index >= 0; Index--)
 	{
 		if (UConversationInstance* Instance = KnownInstances[Index].Get())
 		{
			// Match if any node this conversation has visited belongs to the graph we're editing
			for (const FGuid& VisitedNodeGuid : Instance->GetVisitedNodeGuids())
			{
				if (ConversationDatabase->IsNodeReachable(VisitedNodeGuid))
				{
					MatchingInstances.Add(Instance);
					break;
				}
			}
	    }
	    else
	    {
	    	// Stale conversation
		    KnownInstances.RemoveAt(Index);
	    }
 	}
}

FString FConversationDebugger::DescribeInstance(UConversationInstance* InstanceToDescribe) const
{
	FString ActorDesc;
	if (InstanceToDescribe)
	{
		bool bFirstIteration = true;

		for (const FConversationParticipantEntry& ParticipantEntry : InstanceToDescribe->GetParticipantList())
		{
			if (!bFirstIteration)
			{
				ActorDesc += " + ";
			}

			ActorDesc += ParticipantEntry.Actor.GetName();

			bFirstIteration = false;
		}
	}

	return ActorDesc;
}
