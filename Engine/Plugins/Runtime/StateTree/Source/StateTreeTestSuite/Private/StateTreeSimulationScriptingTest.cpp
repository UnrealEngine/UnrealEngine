// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeTest.h"
#include "StateTreeTestBase.h"
#include "StateTreeTestScriptErrors.h"
#include "StateTreeTestTypes.h"

#include "Conditions/StateTreeCommonConditions.h"
#include "Editor.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "StateTree.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorTypes.h"
#include "StateTreeState.h"

#include <limits>

namespace UE::StateTree::Tests
{

struct FStateTreeTest_SimulationScripting_ScriptExposure : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		const FName ScriptFunctions[] = { GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, StartSimulation),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, TickSimulation),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, ResolveSimulationCondition),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, FinishSimulationTask),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, SendSimulationEvent),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, StopSimulation),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, IsSimulating),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, GetSimulationState),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, ResumeDebuggerAnalysis),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, GetDebuggerTraces),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, StartDebuggerAnalysis),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, StartDebuggerAnalysisFromFile),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, StopDebuggerAnalysis),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, GetDebuggerInstances),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, SelectDebuggerInstance),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, SetDebuggerTime),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, StepDebugger),
			GET_FUNCTION_NAME_CHECKED(UStateTreeEditingSubsystem, GetDebuggerFrame) };
		for (const FName FunctionName : ScriptFunctions)
		{
			const UFunction* Function = UStateTreeEditingSubsystem::StaticClass()->FindFunctionByName(FunctionName);
			AITEST_NOT_NULL(*FString::Printf(TEXT("%s is reflected"), *FunctionName.ToString()), Function);
			AITEST_TRUE(*FString::Printf(TEXT("%s is callable from Python"), *FunctionName.ToString()), Function->HasMetaData(TEXT("PythonCallable")));
			AITEST_FALSE(*FString::Printf(TEXT("%s is not exposed to Blueprints"), *FunctionName.ToString()), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
		}
		const UScriptStruct* ScriptStructs[] = { FStateTreeSimulationState::StaticStruct(), FStateTreeDebuggerTrace::StaticStruct(), FStateTreeDebuggerInstance::StaticStruct(),
			FStateTreeDebuggerActiveState::StaticStruct(), FStateTreeDebuggerEvent::StaticStruct(), FStateTreeDebuggerFrame::StaticStruct() };
		for (const UScriptStruct* ScriptStruct : ScriptStructs)
		{
			AITEST_TRUE(*FString::Printf(TEXT("%s is exported to Python"), *ScriptStruct->GetName()), ScriptStruct->HasMetaData(TEXT("PythonType")));
		}
		AITEST_TRUE(TEXT("The debugger step enum is exported to Python"), StaticEnum<EStateTreeDebuggerStep>()->HasMetaData(TEXT("PythonType")));
		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_SimulationScripting_ScriptExposure, "System.StateTree.SimulationScripting.ScriptExposure");

namespace Private
{
	struct FSimulationTree
	{
		UStateTree* StateTree = nullptr;
		UStateTreeState* StateA = nullptr;
		UStateTreeState* StateB = nullptr;
		FGuid ConditionID;
		FGuid RootTaskID;
		FGuid TaskBID;
	};

	/** Root with a task; child A behind an enter condition that leaves on an event to B; child B with a task whose result ends the tree with the same result. */
	FSimulationTree MakeSimulationTree(UStateTree& StateTree, const FGameplayTag EventTag)
	{
		FSimulationTree Tree;
		Tree.StateTree = &StateTree;
		UStateTreeEditorData& EditorData = *Cast<UStateTreeEditorData>(StateTree.EditorData);
		UStateTreeState& Root = EditorData.AddSubTree(FName("Root"));
		Tree.RootTaskID = Root.AddTask<FTestTask_IntegersOutput>(FName("RootTask")).ID;
		Tree.StateA = &Root.AddChildState(FName("A"));
		Tree.StateB = &Root.AddChildState(FName("B"));
		Tree.ConditionID = Tree.StateA->AddEnterCondition<FStateTreeTestCondition>().ID;
		Tree.StateA->AddTransition(EStateTreeTransitionTrigger::OnEvent, EventTag, EStateTreeTransitionType::GotoState, Tree.StateB);
		Tree.TaskBID = Tree.StateB->AddTask<FTestTask_IntegersOutput>(FName("TaskB")).ID;
		Tree.StateB->AddTransition(EStateTreeTransitionTrigger::OnStateSucceeded, EStateTreeTransitionType::Succeeded);
		Tree.StateB->AddTransition(EStateTreeTransitionTrigger::OnStateFailed, EStateTreeTransitionType::Failed);
		return Tree;
	}

	TArray<FName> ActiveStateNames(const FStateTreeSimulationState& State)
	{
		TArray<FName> Names;
		for (const FStateTreeActiveStateInfo& ActiveState : State.ActiveStates)
		{
			if (!ActiveState.bGlobalTasks)
			{
				Names.Add(ActiveState.StateName);
			}
		}
		return Names;
	}
}

#if WITH_STATETREE_DEBUG
struct FStateTreeTest_SimulationScripting_Simulate : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		AITEST_NOT_NULL(TEXT("The editor exists"), GEditor);
		UStateTreeEditingSubsystem* Subsystem = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>();
		AITEST_NOT_NULL(TEXT("The State Tree editing subsystem exists"), Subsystem);

		UStateTree& StateTree = NewStateTree();
		const Private::FSimulationTree Tree = Private::MakeSimulationTree(StateTree, GetTestTag1());
		const FString TreeName = StateTree.GetName();
		// A failed check returns early; the subsystem would keep the simulation, its thread and the tree.
		ON_SCOPE_EXIT{ Subsystem->StopSimulation(&StateTree); };
		AITEST_EQUAL(TEXT("An uncompiled tree cannot be simulated"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->StartSimulation(&StateTree); }),
			FString::Printf(TEXT("State Tree '%s' must be compiled with no changes since before it can be simulated; compile it first."), *TreeName));
		AITEST_TRUE(TEXT("The tree compiles"), Subsystem->CompileStateTreeWithResult(&StateTree).bSuccess);

		FStateTreeSimulationState State = Subsystem->StartSimulation(&StateTree);
		AITEST_TRUE(TEXT("The simulation runs"), Subsystem->IsSimulating(&StateTree) && State.RunStatus == EStateTreeRunStatus::Running);
		AITEST_TRUE(TEXT("Selecting A waits on its enter condition"), State.bWaitingForCondition && State.PendingConditionID == Tree.ConditionID && State.PendingConditionStateTree == &StateTree);
		AITEST_EQUAL(TEXT("A second start raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->StartSimulation(&StateTree); }),
			FString::Printf(TEXT("State Tree '%s' is already being simulated; stop it with StopSimulation first."), *TreeName));
		AITEST_TRUE(TEXT("A tick while a condition waits raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->TickSimulation(&StateTree); }).StartsWith(
			FString::Printf(TEXT("The simulation of State Tree '%s' is waiting for condition"), *TreeName)));

		State = Subsystem->ResolveSimulationCondition(&StateTree, true);
		AITEST_FALSE(TEXT("The condition is decided"), State.bWaitingForCondition);
		AITEST_TRUE(TEXT("A passed condition selects A"), Private::ActiveStateNames(State) == TArray<FName>({ FName("Root"), FName("A") }));
		const FStateTreeActiveStateInfo* RootInfo = State.ActiveStates.FindByPredicate([](const FStateTreeActiveStateInfo& Info) { return Info.StateName == FName("Root"); });
		AITEST_TRUE(TEXT("The active states report their tasks, running"), RootInfo != nullptr && RootInfo->StateTree == &StateTree && RootInfo->Tasks.Num() == 1
			&& RootInfo->Tasks[0].ID == Tree.RootTaskID && RootInfo->Tasks[0].Status == EStateTreeRunStatus::Running);
		AITEST_EQUAL(TEXT("Deciding a condition nobody waits on raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->ResolveSimulationCondition(&StateTree, true); }),
			FString::Printf(TEXT("The simulation of State Tree '%s' is not waiting for a condition; a tick stops at each condition it tests."), *TreeName));
		AITEST_EQUAL(TEXT("A negative delta time raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->TickSimulation(&StateTree, -1.f); }),
			FString(TEXT("Pass a delta time of 0 seconds or more; got -1.000000.")));
		AITEST_EQUAL(TEXT("An event without a tag raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->SendSimulationEvent(&StateTree, FGameplayTag(), FInstancedStruct(), NAME_None); }),
			FString(TEXT("Pass the event's tag or payload; got neither.")));
		AITEST_EQUAL(TEXT("An event with only a payload is sent, as the event queue takes it"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->SendSimulationEvent(&StateTree, FGameplayTag(), FInstancedStruct::Make(FVector::OneVector)); }), FString());

		Subsystem->SendSimulationEvent(&StateTree, GetTestTag1(), FInstancedStruct(), FName("Test"));
		State = Subsystem->GetSimulationState(&StateTree);
		AITEST_TRUE(TEXT("The event waits for the next tick"), Private::ActiveStateNames(State) == TArray<FName>({ FName("Root"), FName("A") }));
		State = Subsystem->TickSimulation(&StateTree, 0.1f);
		AITEST_TRUE(TEXT("The tick takes A's event transition to B"), !State.bWaitingForCondition && Private::ActiveStateNames(State) == TArray<FName>({ FName("Root"), FName("B") }));

		AITEST_TRUE(TEXT("Finishing a task that is not active raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->FinishSimulationTask(&StateTree, FGuid::NewGuid()); }).EndsWith(
			FString::Printf(TEXT(" is not an enabled task of an active state in the simulation of State Tree '%s'."), *TreeName)));
		Subsystem->FinishSimulationTask(&StateTree, Tree.TaskBID, true);
		State = Subsystem->GetSimulationState(&StateTree);
		const FStateTreeActiveStateInfo* BInfo = State.ActiveStates.FindByPredicate([](const FStateTreeActiveStateInfo& Info) { return Info.StateName == FName("B"); });
		AITEST_TRUE(TEXT("The finished task shows its result at once"), BInfo != nullptr && BInfo->Tasks.Num() == 1 && BInfo->Tasks[0].Status == EStateTreeRunStatus::Succeeded);
		AITEST_EQUAL(TEXT("The finished task's state reacts on the next tick"), State.RunStatus, EStateTreeRunStatus::Running);
		AITEST_EQUAL(TEXT("Finishing the task again raises"), CaptureScriptErrors([Subsystem, &StateTree, &Tree]() { Subsystem->FinishSimulationTask(&StateTree, Tree.TaskBID, false); }),
			FString::Printf(TEXT("Task 'TaskB' of the simulation of State Tree '%s' has already finished."), *TreeName));
		AITEST_TRUE(TEXT("A NaN delta time raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->TickSimulation(&StateTree, std::numeric_limits<float>::quiet_NaN()); }).StartsWith(
			TEXT("Pass a delta time of 0 seconds or more")));
		State = Subsystem->TickSimulation(&StateTree);
		AITEST_EQUAL(TEXT("B's succeeded task completes it and its transition succeeds the tree"), State.RunStatus, EStateTreeRunStatus::Succeeded);
		AITEST_EQUAL(TEXT("A finished simulation does not tick"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->TickSimulation(&StateTree); }),
			FString::Printf(TEXT("The simulation of State Tree '%s' has finished with Succeeded; stop it and start a new one."), *TreeName));

		Subsystem->StopSimulation(&StateTree);
		AITEST_FALSE(TEXT("Stopping ends the simulation"), Subsystem->IsSimulating(&StateTree));
		AITEST_EQUAL(TEXT("A stopped simulation has no state"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->GetSimulationState(&StateTree); }),
			FString::Printf(TEXT("State Tree '%s' is not being simulated; start a simulation with StartSimulation."), *TreeName));

		State = Subsystem->StartSimulation(&StateTree);
		AITEST_TRUE(TEXT("A restart waits on A's condition again"), State.bWaitingForCondition && State.PendingConditionID == Tree.ConditionID);
		State = Subsystem->ResolveSimulationCondition(&StateTree, false);
		AITEST_TRUE(TEXT("A failed condition selects B instead"), Private::ActiveStateNames(State) == TArray<FName>({ FName("Root"), FName("B") }));
		Subsystem->FinishSimulationTask(&StateTree, Tree.TaskBID, false);
		AITEST_EQUAL(TEXT("A failed task fails B and its transition fails the tree"), Subsystem->TickSimulation(&StateTree).RunStatus, EStateTreeRunStatus::Failed);

		AITEST_TRUE(TEXT("Compiling a State Tree ends the simulation"), Subsystem->CompileStateTreeWithResult(&StateTree).bSuccess && !Subsystem->IsSimulating(&StateTree));

		State = Subsystem->StartSimulation(&StateTree);
		AITEST_TRUE(TEXT("A new simulation waits on A's condition"), State.bWaitingForCondition);
		const FString WaitingPrefix = FString::Printf(TEXT("The simulation of State Tree '%s' is waiting for condition"), *TreeName);
		AITEST_TRUE(TEXT("An event while a condition waits raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->SendSimulationEvent(&StateTree, GetTestTag1(), FInstancedStruct()); }).StartsWith(WaitingPrefix));
		AITEST_TRUE(TEXT("Finishing a task while a condition waits raises"), CaptureScriptErrors([Subsystem, &StateTree, &Tree]() { Subsystem->FinishSimulationTask(&StateTree, Tree.RootTaskID); }).StartsWith(WaitingPrefix));
		AITEST_TRUE(TEXT("Compiling while the simulation waits in the middle of a tick ends it before the compiled data changes"),
			Subsystem->CompileStateTreeWithResult(&StateTree).bSuccess && !Subsystem->IsSimulating(&StateTree));

		Subsystem->StartSimulation(&StateTree);
		Subsystem->SetConditionEvaluationMode(&StateTree, Tree.ConditionID, EStateTreeConditionEvaluationMode::ForcedTrue);
		AITEST_TRUE(TEXT("The edit leaves the tree changed since its compile"), StateTree.IsEditorDataDirty());
		AITEST_EQUAL(TEXT("A change to the tree ends the simulation"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->GetSimulationState(&StateTree); }),
			FString::Printf(TEXT("The simulation of State Tree '%s' ended because the tree changed or a play session started; compile the tree and start a new simulation."), *TreeName));
		AITEST_FALSE(TEXT("The ended simulation is gone"), Subsystem->IsSimulating(&StateTree));

		const FString NoTree = TEXT("Pass a State Tree; got None.");
		AITEST_EQUAL(TEXT("Simulating None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->StartSimulation(nullptr); }), NoTree);
		AITEST_EQUAL(TEXT("Stopping None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->StopSimulation(nullptr); }), NoTree);
		AITEST_EQUAL(TEXT("Asking about None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->IsSimulating(nullptr); }), NoTree);
		Subsystem->StopSimulation(&StateTree);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FStateTreeTest_SimulationScripting_Simulate, "System.StateTree.SimulationScripting.Simulate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
#endif // WITH_STATETREE_DEBUG

struct FStateTreeTest_SimulationScripting_DebuggerRefusals : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		AITEST_NOT_NULL(TEXT("The editor exists"), GEditor);
		UStateTreeEditingSubsystem* Subsystem = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>();
		AITEST_NOT_NULL(TEXT("The State Tree editing subsystem exists"), Subsystem);
		UStateTree& StateTree = NewStateTree();
		const FString TreeName = StateTree.GetName();

#if WITH_STATETREE_TRACE_DEBUGGER
		AITEST_EQUAL(TEXT("Listing the traces does not raise"), CaptureScriptErrors([Subsystem]() { Subsystem->GetDebuggerTraces(); }), FString());
		AITEST_EQUAL(TEXT("Analysing an unknown trace raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->StartDebuggerAnalysis(&StateTree, -2); }),
			FString(TEXT("No live trace has ID -2; list the traces with GetDebuggerTraces.")));
		const FString NoAnalysis = FString::Printf(TEXT("State Tree '%s' has no trace analysis; start one with StartDebuggerAnalysis."), *TreeName);
		AITEST_EQUAL(TEXT("Instances without an analysis raise"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->GetDebuggerInstances(&StateTree); }), NoAnalysis);
		AITEST_EQUAL(TEXT("A frame without an analysis raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->GetDebuggerFrame(&StateTree); }), NoAnalysis);
		AITEST_EQUAL(TEXT("Selecting without an analysis raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->SelectDebuggerInstance(&StateTree, 1); }), NoAnalysis);
		AITEST_EQUAL(TEXT("Moving the time without an analysis raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->SetDebuggerTime(&StateTree, 0.); }), NoAnalysis);
		AITEST_EQUAL(TEXT("Stepping without an analysis raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->StepDebugger(&StateTree, EStateTreeDebuggerStep::NextStateChange); }), NoAnalysis);
		AITEST_EQUAL(TEXT("Stopping without an analysis does nothing"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->StopDebuggerAnalysis(&StateTree); }), FString());
		const FString NoTree = TEXT("Pass a State Tree; got None.");
		AITEST_EQUAL(TEXT("A frame of None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->GetDebuggerFrame(nullptr); }), NoTree);
		AITEST_EQUAL(TEXT("Analysing None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->StartDebuggerAnalysis(nullptr, 1); }), NoTree);
		const FString MissingFile = FPaths::Combine(FPaths::ProjectSavedDir(), FString::Printf(TEXT("NoSuchStateTreeTrace_%s.utrace"), *FGuid::NewGuid().ToString()));
		AITEST_EQUAL(TEXT("Analysing a missing trace file raises"), CaptureScriptErrors([Subsystem, &StateTree, &MissingFile]() { Subsystem->StartDebuggerAnalysisFromFile(&StateTree, MissingFile); }),
			FString::Printf(TEXT("No trace file at '%s'."), *MissingFile));
		AITEST_EQUAL(TEXT("Analysing an empty path raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->StartDebuggerAnalysisFromFile(&StateTree, FString()); }), FString(TEXT("No trace file at ''.")));
		AITEST_EQUAL(TEXT("Analysing a file for None raises"), CaptureScriptErrors([Subsystem, &MissingFile]() { Subsystem->StartDebuggerAnalysisFromFile(nullptr, MissingFile); }), NoTree);
		AITEST_EQUAL(TEXT("Stopping the analysis of None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->StopDebuggerAnalysis(nullptr); }), NoTree);
		AITEST_EQUAL(TEXT("Resuming a debugger that is not at a breakpoint raises"), CaptureScriptErrors([Subsystem, &StateTree]() { Subsystem->ResumeDebuggerAnalysis(&StateTree); }),
			FString::Printf(TEXT("The debugger of State Tree '%s' is not stopped at a breakpoint."), *TreeName));
		AITEST_EQUAL(TEXT("Resuming the debugger of None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->ResumeDebuggerAnalysis(nullptr); }), NoTree);
#else
		AITEST_EQUAL(TEXT("Listing the traces raises in a build without the debugger"), CaptureScriptErrors([Subsystem]() { Subsystem->GetDebuggerTraces(); }),
			FString(TEXT("This build has no State Tree debugger, so traces cannot be analysed.")));
#endif // WITH_STATETREE_TRACE_DEBUGGER
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FStateTreeTest_SimulationScripting_DebuggerRefusals, "System.StateTree.SimulationScripting.DebuggerRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

} // namespace UE::StateTree::Tests
