// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AIController.h"
#include "AssetSandbox.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Bool.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Decorators/BTDecorator_Cooldown.h"
#include "BehaviorTree/Tasks/BTTask_FinishWithResult.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "BehaviorTreeGraphNode.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameAIToolsTestHelpers.h"
#include "PlayInEditorDataTypes.h"
#include "ScopedAssetEditor.h"
#include "Scripting/BehaviorTreeDebuggerSubsystem.h"
#include "Scripting/BehaviorTreeEditingSubsystem.h"
#include "Scripting/BlackboardEditingSubsystem.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::GameAIToolsTests::Private
{
	/** How long a Play In Editor case may take, from the session start to the session end. */
	const FTimespan DebuggerSessionTimeout = FTimespan::FromSeconds(60.);

	/** Editor ticks the debugger gets to write the runtime descriptions of a shown step. */
	constexpr int32 MaxTicksForRuntimeDescriptions = 30;

	/** Upper bound on back steps before the oldest recorded step must refuse one. */
	constexpr int32 MaxBackSteps = 1000;

	/** Runs steps on the core ticker, each until it returns true, at most one per tick; Done runs after the last. */
	class FTickedSteps
	{
	public:
		~FTickedSteps()
		{
			Stop();
		}

		void Run(TArray<TFunction<bool()>>&& InSteps, const FDoneDelegate& InDone)
		{
			Stop();
			Steps = MoveTemp(InSteps);
			Next = 0;
			Done = InDone;
			Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
			{
				return Tick();
			}));
		}

		void Stop()
		{
			if (Handle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(Handle);
				Handle.Reset();
			}
		}

	private:
		bool Tick()
		{
			if (Next < Steps.Num() && Steps[Next]())
			{
				++Next;
			}
			if (Next < Steps.Num())
			{
				return true;
			}
			Handle.Reset();
			Done.ExecuteIfBound();
			return false;
		}

		TArray<TFunction<bool()>> Steps;
		int32 Next = 0;
		FDoneDelegate Done;
		FTSTicker::FDelegateHandle Handle;
	};

	bool HaveSameNodes(const TArray<UEdGraphNode*>& A, const TArray<UEdGraphNode*>& B)
	{
		return A.Num() == B.Num() && !A.ContainsByPredicate([&B](UEdGraphNode* Node)
		{
			return !B.Contains(Node);
		});
	}

	const FBehaviorTreeDebuggerNodeState* FindState(const FBehaviorTreeDebuggerStep& Step, const UBehaviorTreeGraphNode* Node)
	{
		return Step.Nodes.FindByPredicate([Node](const FBehaviorTreeDebuggerNodeState& State)
		{
			return State.Node == Node;
		});
	}
}

BEGIN_DEFINE_SPEC(FBehaviorTreeDebuggerSubsystemSpec, "System.AI.Scripting.BehaviorTree.Debugger"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	TUniquePtr<UE::GameAIToolsTests::FAssetSandbox> Sandbox;
	TUniquePtr<UE::GameAIToolsTests::FScopedAssetEditor> Editor;
	UE::GameAIToolsTests::Private::FTickedSteps TickedSteps;
	TStrongObjectPtr<ULevelEditorPlaySettings> PlaySettings;
	/** Whether this case requested a session; cleanup cancels or ends only a session the case requested. */
	bool bRequestedPlaySession = false;

	UBehaviorTree* Tree = nullptr;
	UBlackboardData* Blackboard = nullptr;
	UBehaviorTreeGraphNode* RootComposite = nullptr;
	/** Finishes at once, so the sequence moves on to WaitTask in the same search. */
	UBehaviorTreeGraphNode* FinishTask = nullptr;
	/** Waits for its default five seconds, sixty in MakeOpenCooldownTree, so the tree sits on it once it is reached. */
	UBehaviorTreeGraphNode* WaitTask = nullptr;
	/** A Cooldown decorator on FinishTask; only MakeOpenCooldownTree adds it. */
	UBehaviorTreeGraphNode* CooldownDecorator = nullptr;

	TWeakObjectPtr<UBehaviorTreeComponent> FirstInstance;
	TWeakObjectPtr<UBehaviorTreeComponent> SecondInstance;
	FBehaviorTreeBreakpointHit Hit;
	/** Editor ticks the off-path case has polled since the shown step had WaitTask active. */
	int32 TicksOnWait = 0;

	/** A sequence running FinishTask then WaitTask, on a blackboard with one key, open in its editor. False when the fixture could not be built. */
	bool MakeOpenTree()
	{
		Tree = Sandbox->CreateTree();
		if (!TestNotNull(TEXT("Fixture tree"), Tree))
		{
			return false;
		}
		// the transient package is writable for the blackboard scripting and needs no asset
		Blackboard = NewObject<UBlackboardData>(GetTransientPackage(), NAME_None, RF_Transactional);
		UBlackboardEditingSubsystem::AddKey(Blackboard, TEXT("Flag"), UBlackboardKeyType_Bool::StaticClass());
		Tree->BlackboardAsset = Blackboard;
		RootComposite = UBehaviorTreeEditingSubsystem::AddRootComposite(Tree, UBTComposite_Sequence::StaticClass());
		FinishTask = RootComposite ? UBehaviorTreeEditingSubsystem::AddTask(RootComposite, UBTTask_FinishWithResult::StaticClass()) : nullptr;
		WaitTask = RootComposite ? UBehaviorTreeEditingSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass()) : nullptr;
		// opening the editor clears the debugger flags of every node, so it opens before any breakpoint is set
		Editor = MakeUnique<UE::GameAIToolsTests::FScopedAssetEditor>(*Tree);
		return TestNotNull(TEXT("Fixture root composite"), RootComposite) && TestNotNull(TEXT("Fixture finish task"), FinishTask)
			&& TestNotNull(TEXT("Fixture wait task"), WaitTask) && TestNotNull(TEXT("Fixture editor"), Editor->GetInstance());
	}

	/**
	 * MakeOpenTree with a 30 s Cooldown on FinishTask and WaitTask waiting 60 s: the Cooldown passes the first search, which records
	 * nothing for a passing decorator, and is stamped as the sequence leaves FinishTask, so while the tree sits on WaitTask the
	 * Cooldown is locked, off the active path and unmarked. False when the fixture could not be built.
	 */
	bool MakeOpenCooldownTree()
	{
		if (!MakeOpenTree())
		{
			return false;
		}
		CooldownDecorator = UBehaviorTreeEditingSubsystem::AddDecorator(FinishTask, UBTDecorator_Cooldown::StaticClass());
		if (!TestNotNull(TEXT("Fixture cooldown decorator"), CooldownDecorator))
		{
			return false;
		}
		UBTDecorator_Cooldown* Cooldown = Cast<UBTDecorator_Cooldown>(UBehaviorTreeEditingSubsystem::GetNodeInstance(CooldownDecorator));
		UBTTask_Wait* Wait = Cast<UBTTask_Wait>(UBehaviorTreeEditingSubsystem::GetNodeInstance(WaitTask));
		if (!TestNotNull(TEXT("Fixture cooldown"), Cooldown) || !TestNotNull(TEXT("Fixture wait"), Wait))
		{
			return false;
		}
		Cooldown->CoolDownTime = FValueOrBBKey_Float(30.f);
		Wait->WaitTime = FValueOrBBKey_Float(60.f);
		return true;
	}

	/** Queues a one-process Play In Editor session; it starts on a later editor tick. */
	void RequestPlaySession()
	{
		// the user's settings can ask for separate processes, which save content first and can prompt
		PlaySettings.Reset(NewObject<ULevelEditorPlaySettings>());
		PlaySettings->SetRunUnderOneProcess(true);
		PlaySettings->SetPlayNumberOfClients(1);
		PlaySettings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
		PlaySettings->bLaunchSeparateServer = false;
		FRequestPlaySessionParams Params;
		Params.WorldType = EPlaySessionWorldType::PlayInEditor;
		Params.EditorPlaySettings = PlaySettings.Get();
		GEditor->RequestPlaySession(Params);
		bRequestedPlaySession = true;
	}

	/** An AI controller in the play world running Tree; null when it could not be started. */
	UBehaviorTreeComponent* StartInstance()
	{
		AAIController* Controller = GEditor->PlayWorld ? GEditor->PlayWorld->SpawnActor<AAIController>() : nullptr;
		if (!Controller || !Controller->RunBehaviorTree(Tree))
		{
			return nullptr;
		}
		return Cast<UBehaviorTreeComponent>(Controller->GetBrainComponent());
	}

	/** With a breakpoint on WaitTask, starts a session and one instance, and runs until the debugger stops on the breakpoint. */
	TArray<TFunction<bool()>> StopOnWaitTaskBreakpoint()
	{
		UBehaviorTreeDebuggerSubsystem::AddBreakpoint(WaitTask);
		RequestPlaySession();

		TArray<TFunction<bool()>> Steps;
		Steps.Add([this]()
		{
			if (!GEditor->PlayWorld)
			{
				return false;
			}
			FirstInstance = StartInstance();
			TestTrue(TEXT("An instance runs the tree"), FirstInstance.IsValid());
			return true;
		});
		Steps.Add([]()
		{
			return UBehaviorTreeDebuggerSubsystem::IsPlaySessionPaused();
		});
		Steps.Add([this]()
		{
			Hit = UBehaviorTreeDebuggerSubsystem::GetBreakpointHit(Tree);
			TestTrue(TEXT("Paused on the wait task's breakpoint"), Hit.bHit && Hit.Node == WaitTask);
			TestTrue(TEXT("The hit shows the breakpoint arrow"), ShowsBreakpointArrow());
			return true;
		});
		return Steps;
	}

	/** Whether any node of the shown step carries the breakpoint arrow. */
	bool ShowsBreakpointArrow()
	{
		return UBehaviorTreeDebuggerSubsystem::GetShownStep(Tree).Nodes.ContainsByPredicate([](const FBehaviorTreeDebuggerNodeState& State)
		{
			return State.bBreakpointTrigger;
		});
	}

	void ExpectRaise(const TCHAR* What, const TCHAR* Expected, TFunction<void()>&& Call)
	{
		UE::GameAIToolsTests::TestRaises(*this, What, Expected, MoveTemp(Call));
	}
END_DEFINE_SPEC(FBehaviorTreeDebuggerSubsystemSpec)

void FBehaviorTreeDebuggerSubsystemSpec::Define()
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::Private;
	using FSubsystem = UBehaviorTreeDebuggerSubsystem;

	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FAssetSandbox>(TEXT("BTDebuggerTest"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	// a failed or timed-out case can leave its session running; it ends before the editor closes
	LatentAfterEach([this](const FDoneDelegate& Done)
	{
		TickedSteps.Stop();
		if (bRequestedPlaySession && GEditor->IsPlaySessionRequestQueued())
		{
			GEditor->CancelRequestPlaySession();
		}
		if (bRequestedPlaySession && GEditor->PlayWorld)
		{
			GEditor->RequestEndPlayMap();
		}
		TickedSteps.Run({ [this]() { return !bRequestedPlaySession || GEditor->PlayWorld == nullptr; } }, FDoneDelegate::CreateLambda([this, Done]()
		{
			Editor.Reset();
			PlaySettings.Reset();
			bRequestedPlaySession = false;
			Tree = nullptr;
			Blackboard = nullptr;
			RootComposite = nullptr;
			FinishTask = nullptr;
			WaitTask = nullptr;
			CooldownDecorator = nullptr;
			FirstInstance.Reset();
			SecondInstance.Reset();
			Hit = FBehaviorTreeBreakpointHit();
			TicksOnWait = 0;
			Done.Execute();
		}));
	});

	Describe(TEXT("Outside a Play In Editor session"), [this]()
	{
		It(TEXT("Adds, disables, enables and removes breakpoints by marking the node, leaving the selection alone"), [this]()
		{
			if (!MakeOpenTree())
			{
				return;
			}
			UBehaviorTreeEditingSubsystem::SelectGraphNodes(Tree, { FinishTask });
			const TArray<UEdGraphNode*> SelectionBefore = UBehaviorTreeEditingSubsystem::GetSelectedGraphNodes(Tree);

			TestEqual(TEXT("No breakpoint at first"), FSubsystem::GetBreakpoints(Tree).Num(), 0);
			FSubsystem::AddBreakpoint(WaitTask);
			TArray<FBehaviorTreeBreakpoint> Breakpoints = FSubsystem::GetBreakpoints(Tree);
			if (TestEqual(TEXT("One breakpoint after AddBreakpoint"), Breakpoints.Num(), 1))
			{
				TestTrue(TEXT("It is on the wait task"), Breakpoints[0].Node == WaitTask);
				TestTrue(TEXT("It is enabled"), Breakpoints[0].bEnabled);
			}
			FSubsystem::AddBreakpoint(WaitTask);
			TestEqual(TEXT("A second AddBreakpoint adds nothing"), FSubsystem::GetBreakpoints(Tree).Num(), 1);

			FSubsystem::SetBreakpointEnabled(WaitTask, false);
			Breakpoints = FSubsystem::GetBreakpoints(Tree);
			TestTrue(TEXT("Disabled breakpoint is still listed, disabled"), Breakpoints.Num() == 1 && !Breakpoints[0].bEnabled);
			FSubsystem::SetBreakpointEnabled(WaitTask, false);
			TestTrue(TEXT("Disabling again keeps it disabled"), FSubsystem::GetBreakpoints(Tree).Num() == 1 && !WaitTask->bIsBreakpointEnabled);
			FSubsystem::SetBreakpointEnabled(WaitTask, true);
			TestTrue(TEXT("Enabled again"), WaitTask->bHasBreakpoint && WaitTask->bIsBreakpointEnabled);

			FSubsystem::AddBreakpoint(RootComposite);
			TestEqual(TEXT("The root composite takes a breakpoint"), FSubsystem::GetBreakpoints(Tree).Num(), 2);
			FSubsystem::RemoveBreakpoint(RootComposite);
			FSubsystem::RemoveBreakpoint(WaitTask);
			TestEqual(TEXT("No breakpoint after RemoveBreakpoint"), FSubsystem::GetBreakpoints(Tree).Num(), 0);
			TestFalse(TEXT("Removed breakpoint clears both flags"), WaitTask->bHasBreakpoint || WaitTask->bIsBreakpointEnabled);

			TestTrue(TEXT("The selection is untouched"), HaveSameNodes(SelectionBefore, UBehaviorTreeEditingSubsystem::GetSelectedGraphNodes(Tree)));
		});

		It(TEXT("Breakpoint functions raise for nodes that cannot hold one, have none or are not live"), [this]()
		{
			if (!MakeOpenTree())
			{
				return;
			}
			ExpectRaise(TEXT("AddBreakpoint null"), TEXT("Node is null"), []()
			{
				FSubsystem::AddBreakpoint(nullptr);
			});
			UBehaviorTreeGraphNode* Decorator = UBehaviorTreeEditingSubsystem::AddDecorator(WaitTask, UBTDecorator_Cooldown::StaticClass());
			if (TestNotNull(TEXT("Decorator added"), Decorator))
			{
				ExpectRaise(TEXT("AddBreakpoint on a decorator"), TEXT("cannot hold a breakpoint"), [Decorator]()
				{
					FSubsystem::AddBreakpoint(Decorator);
				});
			}
			ExpectRaise(TEXT("RemoveBreakpoint without one"), TEXT("has no breakpoint"), [this]()
			{
				FSubsystem::RemoveBreakpoint(WaitTask);
			});
			ExpectRaise(TEXT("SetBreakpointEnabled without one"), TEXT("has no breakpoint"), [this]()
			{
				FSubsystem::SetBreakpointEnabled(WaitTask, false);
			});

			UBehaviorTreeGraphNode* Removed = FinishTask;
			UBehaviorTreeEditingSubsystem::RemoveGraphNode(Removed);
			ExpectRaise(TEXT("AddBreakpoint on a removed node"), TEXT("is not a live node"), [Removed]()
			{
				FSubsystem::AddBreakpoint(Removed);
			});
			// a node whose class is missing keeps no node instance
			WaitTask->NodeInstance = nullptr;
			ExpectRaise(TEXT("AddBreakpoint on a node without a node instance"), TEXT("has no node instance"), [this]()
			{
				FSubsystem::AddBreakpoint(WaitTask);
			});
			TestEqual(TEXT("No breakpoint was added by the refused calls"), FSubsystem::GetBreakpoints(Tree).Num(), 0);
		});

		It(TEXT("Every tree function raises for a null tree and for a tree without an open editor"), [this]()
		{
			if (!MakeOpenTree())
			{
				return;
			}
			Editor.Reset();
			const TCHAR* NotOpen = TEXT("has no open Behavior Tree editor");
			ExpectRaise(TEXT("AddBreakpoint, closed editor"), NotOpen, [this]() { FSubsystem::AddBreakpoint(WaitTask); });
			ExpectRaise(TEXT("GetBreakpoints, closed editor"), NotOpen, [this]() { FSubsystem::GetBreakpoints(Tree); });
			ExpectRaise(TEXT("GetDebuggableInstances, closed editor"), NotOpen, [this]() { FSubsystem::GetDebuggableInstances(Tree); });
			ExpectRaise(TEXT("GetDebuggedInstance, closed editor"), NotOpen, [this]() { FSubsystem::GetDebuggedInstance(Tree); });
			ExpectRaise(TEXT("GetBreakpointHit, closed editor"), NotOpen, [this]() { FSubsystem::GetBreakpointHit(Tree); });
			ExpectRaise(TEXT("GetShownStep, closed editor"), NotOpen, [this]() { FSubsystem::GetShownStep(Tree); });
			ExpectRaise(TEXT("StepBackOver, closed editor"), NotOpen, [this]() { FSubsystem::StepBackOver(Tree); });

			const TCHAR* NullTree = TEXT("BehaviorTree is null");
			ExpectRaise(TEXT("GetBreakpoints null"), NullTree, []() { FSubsystem::GetBreakpoints(nullptr); });
			ExpectRaise(TEXT("SetDebuggedInstance null tree"), NullTree, []() { FSubsystem::SetDebuggedInstance(nullptr, nullptr); });
			ExpectRaise(TEXT("GetShownStep null"), NullTree, []() { FSubsystem::GetShownStep(nullptr); });
			ExpectRaise(TEXT("StepForwardInto null"), NullTree, []() { FSubsystem::StepForwardInto(nullptr); });
		});

		It(TEXT("Session functions read nothing shown and refuse to pause, resume, step or debug an instance"), [this]()
		{
			if (!MakeOpenTree() || !TestNull(TEXT("No session runs"), GEditor->PlayWorld.Get()))
			{
				return;
			}
			TestFalse(TEXT("IsPlaySessionPaused"), FSubsystem::IsPlaySessionPaused());
			TestEqual(TEXT("GetDebuggableInstances"), FSubsystem::GetDebuggableInstances(Tree).Num(), 0);
			TestNull(TEXT("GetDebuggedInstance"), FSubsystem::GetDebuggedInstance(Tree));
			TestFalse(TEXT("GetBreakpointHit"), FSubsystem::GetBreakpointHit(Tree).bHit);
			const FBehaviorTreeDebuggerStep Shown = FSubsystem::GetShownStep(Tree);
			TestEqual(TEXT("GetShownStep shows no step"), Shown.StepId, FBehaviorTreeExecutionStep::InvalidExecutionId);
			TestEqual(TEXT("GetShownStep has no saved values"), Shown.SavedBlackboardValues.Num(), 0);
			TestEqual(TEXT("GetShownStep has no current values"), Shown.CurrentBlackboardValues.Num(), 0);

			const TCHAR* NoSession = TEXT("no Play In Editor session");
			ExpectRaise(TEXT("PausePlaySession"), NoSession, []() { FSubsystem::PausePlaySession(); });
			ExpectRaise(TEXT("ResumePlaySession"), NoSession, []() { FSubsystem::ResumePlaySession(); });
			ExpectRaise(TEXT("StepBackInto"), NoSession, [this]() { FSubsystem::StepBackInto(Tree); });
			ExpectRaise(TEXT("StepOut"), NoSession, [this]() { FSubsystem::StepOut(Tree); });
			ExpectRaise(TEXT("SetDebuggedInstance null instance"), TEXT("Instance is null"), [this]()
			{
				FSubsystem::SetDebuggedInstance(Tree, nullptr);
			});
			UBehaviorTreeComponent* Unstarted = NewObject<UBehaviorTreeComponent>(GetTransientPackage());
			ExpectRaise(TEXT("SetDebuggedInstance without a session"), NoSession, [this, Unstarted]()
			{
				FSubsystem::SetDebuggedInstance(Tree, Unstarted);
			});
		});
	});

	Describe(TEXT("During a Play In Editor session"), [this]()
	{
		LatentIt(TEXT("Stops on a breakpoint, reads the hit and the shown step, steps through history and debugs another instance")
			, DebuggerSessionTimeout, [this](const FDoneDelegate& Done)
		{
			if (!MakeOpenTree() || !TestNull(TEXT("No session runs before the case"), GEditor->PlayWorld.Get()))
			{
				Done.Execute();
				return;
			}
			// set outside the session; the debugger collects it when the session starts
			FSubsystem::AddBreakpoint(WaitTask);
			RequestPlaySession();

			TArray<TFunction<bool()>> Steps;
			Steps.Add([this]()
			{
				if (!GEditor->PlayWorld)
				{
					return false;
				}
				// the first tree started is the one the debugger binds to
				FirstInstance = StartInstance();
				SecondInstance = StartInstance();
				TestTrue(TEXT("Two instances run the tree"), FirstInstance.IsValid() && SecondInstance.IsValid());
				return true;
			});
			Steps.Add([]()
			{
				return FSubsystem::IsPlaySessionPaused();
			});
			Steps.Add([this]()
			{
				UBehaviorTreeComponent* First = FirstInstance.Get();
				UBehaviorTreeComponent* Second = SecondInstance.Get();
				if (!First || !Second)
				{
					AddError(TEXT("The instances are gone after the breakpoint hit."));
					return true;
				}

				Hit = FSubsystem::GetBreakpointHit(Tree);
				TestTrue(TEXT("Paused on a breakpoint"), Hit.bHit);
				TestTrue(TEXT("The hit is on the wait task"), Hit.Node == WaitTask);
				TestTrue(TEXT("The wait task is active"), Hit.ActiveNodes.Contains(WaitTask));
				TestTrue(TEXT("The sequence is active"), Hit.ActiveNodes.Contains(RootComposite));
				TestNotEqual(TEXT("The hit has a step"), Hit.StepId, FBehaviorTreeExecutionStep::InvalidExecutionId);

				TestTrue(TEXT("The first instance is debugged"), FSubsystem::GetDebuggedInstance(Tree) == First);
				const TArray<UBehaviorTreeComponent*> Debuggable = FSubsystem::GetDebuggableInstances(Tree);
				TestTrue(TEXT("Both instances are debuggable"), Debuggable.Num() == 2 && Debuggable.Contains(First) && Debuggable.Contains(Second));

				const FBehaviorTreeDebuggerStep Shown = FSubsystem::GetShownStep(Tree);
				TestEqual(TEXT("The shown step is the hit's"), Shown.StepId, Hit.StepId);
				const FBehaviorTreeDebuggerNodeState* WaitState = FindState(Shown, WaitTask);
				if (TestNotNull(TEXT("The wait task is marked"), WaitState))
				{
					TestTrue(TEXT("Marked active"), WaitState->bActive);
					TestTrue(TEXT("Marked with the breakpoint arrow"), WaitState->bBreakpointTrigger);
					const UBTNode* WaitInstance = Cast<UBTNode>(WaitTask->NodeInstance);
					const bool bIndexMatches = WaitInstance && WaitState->ExecutionIndex == WaitInstance->GetExecutionIndex();
					TestTrue(TEXT("Its execution index is the node instance's"), bIndexMatches);
				}
				// the blackboard can also hold the SelfActor key the AI config adds to every new blackboard
				const auto HasFlag = [](const FBlackboardValueDescription& Value) { return Value.Key == TEXT("Flag"); };
				TestTrue(TEXT("The saved values list the blackboard's key"), Shown.SavedBlackboardValues.ContainsByPredicate(HasFlag));
				TestTrue(TEXT("The current values list the blackboard's key"), Shown.CurrentBlackboardValues.ContainsByPredicate(HasFlag));
				TestEqual(TEXT("Saved and current values list the same keys"), Shown.SavedBlackboardValues.Num(), Shown.CurrentBlackboardValues.Num());

				// during the session a breakpoint goes through the editor's command on a temporary selection
				const TArray<UEdGraphNode*> SelectionBefore = UBehaviorTreeEditingSubsystem::GetSelectedGraphNodes(Tree);
				FSubsystem::AddBreakpoint(FinishTask);
				TestTrue(TEXT("Breakpoint added during the session"), FinishTask->bHasBreakpoint && FinishTask->bIsBreakpointEnabled);
				FSubsystem::SetBreakpointEnabled(FinishTask, false);
				TestFalse(TEXT("Breakpoint disabled during the session"), FinishTask->bIsBreakpointEnabled);
				FSubsystem::RemoveBreakpoint(FinishTask);
				TestFalse(TEXT("Breakpoint removed during the session"), FinishTask->bHasBreakpoint);
				TestTrue(TEXT("The selection set is put back")
					, HaveSameNodes(SelectionBefore, UBehaviorTreeEditingSubsystem::GetSelectedGraphNodes(Tree)));

				// the steps before the hit come from the same run, where the wait task was not active yet
				FSubsystem::StepBackInto(Tree);
				const FBehaviorTreeDebuggerStep Back = FSubsystem::GetShownStep(Tree);
				TestNotEqual(TEXT("A back step shows another step"), Back.StepId, Hit.StepId);
				TestFalse(TEXT("A back step does not show the newest step"), Back.bShowingCurrentState);
				TestFalse(TEXT("No hit on a step where the breakpoint's node is inactive"), FSubsystem::GetBreakpointHit(Tree).bHit);
				FSubsystem::StepForwardInto(Tree);
				TestEqual(TEXT("A forward step returns to the hit's step"), FSubsystem::GetShownStep(Tree).StepId, Hit.StepId);
				TestTrue(TEXT("The hit reads again on its step"), FSubsystem::GetBreakpointHit(Tree).bHit);
				FSubsystem::StepBackOver(Tree);
				TestNotEqual(TEXT("A back-over step shows another step"), FSubsystem::GetShownStep(Tree).StepId, Hit.StepId);
				FSubsystem::StepForwardOver(Tree);
				TestEqual(TEXT("A forward-over step returns to the hit's step"), FSubsystem::GetShownStep(Tree).StepId, Hit.StepId);

				FString Refusal;
				for (int32 Count = 0; Count < MaxBackSteps && Refusal.IsEmpty(); ++Count)
				{
					Refusal = CaptureRaise([this]() { FSubsystem::StepBackInto(Tree); });
				}
				TestTrue(FString::Printf(TEXT("Stepping past the oldest step raises: '%s'"), *Refusal), Refusal.Contains(TEXT("no step available")));
				// the tree runs no subtree, so whether Step Out has a target depends on the recorded steps; it either moves or refuses
				const int32 BeforeOut = FSubsystem::GetShownStep(Tree).StepId;
				const FString OutRefusal = CaptureRaise([this]() { FSubsystem::StepOut(Tree); });
				const bool bStepOutBehaved = OutRefusal.IsEmpty()
					? FSubsystem::GetShownStep(Tree).StepId != BeforeOut
					: OutRefusal.Contains(TEXT("no step available"));
				TestTrue(FString::Printf(TEXT("StepOut moves or refuses for lack of a step: '%s'"), *OutRefusal), bStepOutBehaved);

				UBehaviorTreeComponent* NotRunning = NewObject<UBehaviorTreeComponent>(First->GetOwner());
				ExpectRaise(TEXT("SetDebuggedInstance with a component not running the tree"), TEXT("not in the instance dropdown")
					, [this, NotRunning]()
				{
					FSubsystem::SetDebuggedInstance(Tree, NotRunning);
				});
				// started while the session is paused, so it has recorded no step and the dropdown does not list it
				UBehaviorTreeComponent* Unstepped = StartInstance();
				if (TestNotNull(TEXT("A third instance runs the tree"), Unstepped))
				{
					TestFalse(TEXT("An instance without a recorded step is not debuggable")
						, FSubsystem::GetDebuggableInstances(Tree).Contains(Unstepped));
					ExpectRaise(TEXT("SetDebuggedInstance with an instance without a recorded step"), TEXT("not in the instance dropdown")
						, [this, Unstepped]()
					{
						FSubsystem::SetDebuggedInstance(Tree, Unstepped);
					});
				}
				FSubsystem::SetDebuggedInstance(Tree, Second);
				TestTrue(TEXT("The second instance is debugged"), FSubsystem::GetDebuggedInstance(Tree) == Second);

				FSubsystem::RemoveBreakpoint(WaitTask);
				TestEqual(TEXT("No breakpoint left"), FSubsystem::GetBreakpoints(Tree).Num(), 0);

				FSubsystem::PausePlaySession();
				TestTrue(TEXT("Pausing a paused session keeps it paused"), FSubsystem::IsPlaySessionPaused());
				FSubsystem::ResumePlaySession();
				TestFalse(TEXT("Resumed"), FSubsystem::IsPlaySessionPaused());
				TestFalse(TEXT("No hit while running"), FSubsystem::GetBreakpointHit(Tree).bHit);
				ExpectRaise(TEXT("Stepping while running"), TEXT("not paused"), [this]() { FSubsystem::StepBackInto(Tree); });
				FSubsystem::ResumePlaySession();
				TestFalse(TEXT("Resuming a running session keeps it running"), FSubsystem::IsPlaySessionPaused());
				FSubsystem::PausePlaySession();
				TestTrue(TEXT("Paused by hand"), FSubsystem::IsPlaySessionPaused());
				FSubsystem::ResumePlaySession();

				GEditor->RequestEndPlayMap();
				return true;
			});
			Steps.Add([]()
			{
				return GEditor->PlayWorld == nullptr;
			});
			Steps.Add([this]()
			{
				TestNull(TEXT("No debugged instance after the session"), FSubsystem::GetDebuggedInstance(Tree));
				TestFalse(TEXT("Not paused after the session"), FSubsystem::IsPlaySessionPaused());
				TestFalse(TEXT("No hit after the session"), FSubsystem::GetBreakpointHit(Tree).bHit);
				TestEqual(TEXT("No debuggable instance after the session"), FSubsystem::GetDebuggableInstances(Tree).Num(), 0);
				return true;
			});
			TickedSteps.Run(MoveTemp(Steps), Done);
		});

		LatentIt(TEXT("Clears the breakpoint arrow when the session resumes"), DebuggerSessionTimeout, [this](const FDoneDelegate& Done)
		{
			if (!MakeOpenTree() || !TestNull(TEXT("No session runs before the case"), GEditor->PlayWorld.Get()))
			{
				Done.Execute();
				return;
			}
			TArray<TFunction<bool()>> Steps = StopOnWaitTaskBreakpoint();
			Steps.Add([this]()
			{
				// the wait task runs for five seconds, so no new step redraws the tree right after the resume
				FSubsystem::ResumePlaySession();
				TestFalse(TEXT("Resumed"), FSubsystem::IsPlaySessionPaused());
				TestFalse(TEXT("No breakpoint arrow once resumed"), ShowsBreakpointArrow());
				GEditor->RequestEndPlayMap();
				return true;
			});
			Steps.Add([]()
			{
				return GEditor->PlayWorld == nullptr;
			});
			TickedSteps.Run(MoveTemp(Steps), Done);
		});

		LatentIt(TEXT("Clears the breakpoint arrow when the session ends while stopped on a hit"), DebuggerSessionTimeout
			, [this](const FDoneDelegate& Done)
		{
			if (!MakeOpenTree() || !TestNull(TEXT("No session runs before the case"), GEditor->PlayWorld.Get()))
			{
				Done.Execute();
				return;
			}
			TArray<TFunction<bool()>> Steps = StopOnWaitTaskBreakpoint();
			Steps.Add([]()
			{
				GEditor->RequestEndPlayMap();
				return true;
			});
			Steps.Add([]()
			{
				return GEditor->PlayWorld == nullptr;
			});
			Steps.Add([this]()
			{
				TestFalse(TEXT("No breakpoint arrow after the session"), ShowsBreakpointArrow());
				return true;
			});
			TickedSteps.Run(MoveTemp(Steps), Done);
		});

		LatentIt(TEXT("Lists an unmarked node off the active path with the runtime description it shows"), DebuggerSessionTimeout
			, [this](const FDoneDelegate& Done)
		{
			if (!MakeOpenCooldownTree() || !TestNull(TEXT("No session runs before the case"), GEditor->PlayWorld.Get()))
			{
				Done.Execute();
				return;
			}
			RequestPlaySession();

			TArray<TFunction<bool()>> Steps;
			Steps.Add([this]()
			{
				if (!GEditor->PlayWorld)
				{
					return false;
				}
				FirstInstance = StartInstance();
				TestTrue(TEXT("An instance runs the tree"), FirstInstance.IsValid());
				return true;
			});
			Steps.Add([this]()
			{
				const FBehaviorTreeDebuggerStep Shown = FSubsystem::GetShownStep(Tree);
				const FBehaviorTreeDebuggerNodeState* WaitState = FindState(Shown, WaitTask);
				if (!WaitState || !WaitState->bActive)
				{
					return false;
				}
				// the Cooldown shows a description from the step that leaves FinishTask until it unlocks at 30 s
				const FBehaviorTreeDebuggerNodeState* CooldownState = FindState(Shown, CooldownDecorator);
				if (!CooldownState && ++TicksOnWait < MaxTicksForRuntimeDescriptions)
				{
					return false;
				}
				if (!TestNotNull(TEXT("The Cooldown is listed while the tree sits on the wait task"), CooldownState))
				{
					GEditor->RequestEndPlayMap();
					return true;
				}
				TestTrue(TEXT("The first instance is debugged"), FSubsystem::GetDebuggedInstance(Tree) == FirstInstance.Get());
				TestFalse(TEXT("The Cooldown is not active"), CooldownState->bActive);
				TestFalse(TEXT("The Cooldown has no search-passed mark"), CooldownState->bSearchPassed);
				TestFalse(TEXT("The Cooldown has no search-failed mark"), CooldownState->bSearchFailed);
				TestEqual(TEXT("The Cooldown is not on the search path"), CooldownState->SearchPathIndex, INDEX_NONE);
				TestTrue(FString::Printf(TEXT("The Cooldown shows its time left: '%s'"), *CooldownState->RuntimeDescription)
					, CooldownState->RuntimeDescription.StartsWith(TEXT("unlock in")));
				GEditor->RequestEndPlayMap();
				return true;
			});
			Steps.Add([]()
			{
				return GEditor->PlayWorld == nullptr;
			});
			TickedSteps.Run(MoveTemp(Steps), Done);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
