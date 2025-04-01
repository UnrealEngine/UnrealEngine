// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeTest.h"
#include "StateTreeTestBase.h"
#include "StateTreeTestTypes.h"

#include "StateTreeCompilerLog.h"
#include "StateTreeEditorData.h"
#include "StateTreeCompiler.h"

#define LOCTEXT_NAMESPACE "AITestSuite_StateTreeTestWeakContext"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::StateTree::Tests
{
struct FStateTreeTest_WeakContext_FinishTask : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		//Tree 1 (with globals)
		//	Root
		//		State1 -> Next
		//			State2 -> Success

		struct FWeakContext
		{
			FStateTreeWeakExecutionContext ContextTree1GlobalTask1;
			FStateTreeWeakExecutionContext ContextTree1GlobalTask2;
			FStateTreeWeakExecutionContext ContextTree1RootTask1;
			FStateTreeWeakExecutionContext ContextTree1RootTask2;
			FStateTreeWeakExecutionContext ContextTree1State1Task1;
			FStateTreeWeakExecutionContext ContextTree1State1Task2;
			FStateTreeWeakExecutionContext ContextTree1State2Task1;
			FStateTreeWeakExecutionContext ContextTree1State2Task2;
			FStateTreeWeakTaskRef TaskTree1GlobalTask1;
			FStateTreeWeakTaskRef TaskTree1GlobalTask2;
			FStateTreeWeakTaskRef TaskTree1RootTask1;
			FStateTreeWeakTaskRef TaskTree1RootTask2;
			FStateTreeWeakTaskRef TaskTree1State1Task1;
			FStateTreeWeakTaskRef TaskTree1State1Task2;
			FStateTreeWeakTaskRef TaskTree1State2Task1;
			FStateTreeWeakTaskRef TaskTree1State2Task2;

			bool bWhen_Tree1GlobalTask1_Finish_Tree1GlobalTask2 = false;
			bool bWhen_TaskTree1State1Task1_Finish_TaskTree1State1Task2 = false;
			bool bWhen_TaskTree1State1Task2_Finish_TaskTree1State1Task1 = false;
			bool bWhen_TaskTree1State1Task2_Finish_TaskTree1State1Task2 = false;
			bool bWhen_TaskTree1State1Task2_Finish_Tree1GlobalTask2 = false;
		};
		FWeakContext WeakContext;

		UStateTree& StateTree1 = NewStateTree();
		{
			UStateTreeEditorData& EditorData1 = *Cast<UStateTreeEditorData>(StateTree1.EditorData);
			{
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1GlobalTask1 = EditorData1.AddGlobalTask<FTestTask_PrintValue>(FName(TEXT("Tree1GlobalTask1")));
				Tree1GlobalTask1.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1GlobalTask1 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1GlobalTask1 = Context.MakeWeakTaskRef(*Task);
					};
				Tree1GlobalTask1.GetNode().CustomTickFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						if (WeakContext.bWhen_Tree1GlobalTask1_Finish_Tree1GlobalTask2)
						{
							WeakContext.ContextTree1GlobalTask1.FinishTask(WeakContext.TaskTree1GlobalTask1, EStateTreeFinishTaskType::Failed);
						}
					};
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1GlobalTask2 = EditorData1.AddGlobalTask<FTestTask_PrintValue>(FName(TEXT("Tree1GlobalTask2")));
				Tree1GlobalTask2.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1GlobalTask2 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1GlobalTask2 = Context.MakeWeakTaskRef(*Task);
					};
			}
			UStateTreeState& Root1 = EditorData1.AddSubTree("Tree1StateRoot");
			{
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1StateRootTask1 = Root1.AddTask<FTestTask_PrintValue>(FName(TEXT("Tree1RootTask1")));
				Tree1StateRootTask1.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1RootTask1 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1RootTask1 = Context.MakeWeakTaskRef(*Task);
					};
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1StateRootTask2 = Root1.AddTask<FTestTask_PrintValue>(FName(TEXT("Tree1RootTask2")));
				Tree1StateRootTask2.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1RootTask2 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1RootTask2 = Context.MakeWeakTaskRef(*Task);
					};
			}
			UStateTreeState& State1 = Root1.AddChildState("Tree1State1");
			{
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1State1Task1 = State1.AddTask<FTestTask_PrintValue>(FName(TEXT("Tree1State1Task1")));
				Tree1State1Task1.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1State1Task1 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1State1Task1 = Context.MakeWeakTaskRef(*Task);
					};
				Tree1State1Task1.GetNode().CustomTickFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						if (WeakContext.bWhen_TaskTree1State1Task1_Finish_TaskTree1State1Task2)
						{
							WeakContext.ContextTree1State1Task2.FinishTask(WeakContext.TaskTree1State1Task2, EStateTreeFinishTaskType::Failed);
						}
					};				
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1State1Task2 = State1.AddTask<FTestTask_PrintValue>(FName(TEXT("Tree1State1Task2")));
				Tree1State1Task2.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1State1Task2 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1State1Task2 = Context.MakeWeakTaskRef(*Task);
					};
				Tree1State1Task2.GetNode().CustomTickFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						if (WeakContext.bWhen_TaskTree1State1Task2_Finish_TaskTree1State1Task2)
						{
							WeakContext.ContextTree1State1Task2.FinishTask(WeakContext.TaskTree1State1Task2, EStateTreeFinishTaskType::Failed);
						}
						if (WeakContext.bWhen_TaskTree1State1Task2_Finish_TaskTree1State1Task1)
						{
							WeakContext.ContextTree1State1Task1.FinishTask(WeakContext.TaskTree1State1Task1, EStateTreeFinishTaskType::Failed);
						}
						if (WeakContext.bWhen_TaskTree1State1Task2_Finish_Tree1GlobalTask2)
						{
							WeakContext.ContextTree1GlobalTask2.FinishTask(WeakContext.TaskTree1GlobalTask2, EStateTreeFinishTaskType::Failed);
						}
					};
			}
			UStateTreeState& State2 = State1.AddChildState("Tree1State2");
			{
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1State2Task1 = State2.AddTask<FTestTask_PrintValue>(FName(TEXT("Tree1State2Task1")));
				Tree1State2Task1.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1State2Task1 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1State2Task1 = Context.MakeWeakTaskRef(*Task);
					};
				TStateTreeEditorNode<FTestTask_PrintValue>& Tree1State2Task2 = State2.AddTask<FTestTask_PrintValue>(FName(TEXT("Tree1State2Task2")));
				Tree1State2Task2.GetNode().CustomEnterStateFunc = [&WeakContext](FStateTreeExecutionContext& Context, const FTestTask_PrintValue* Task)
					{
						WeakContext.ContextTree1State2Task2 = Context.MakeWeakExecutionContext();
						WeakContext.TaskTree1State2Task2 = Context.MakeWeakTaskRef(*Task);
					};
			}
		}

		// Compile tree
		{
			FStateTreeCompilerLog Log;
			FStateTreeCompiler Compiler(Log);
			const bool bResult = Compiler.Compile(StateTree1);
			AITEST_TRUE("StateTree1 should get compiled", bResult);
		}

		// Create context
		FStateTreeInstanceData InstanceData;
		{
			{
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				const bool bInitSucceeded = Exec.IsValid();
				AITEST_TRUE("StateTree should init", bInitSucceeded);
			}
			{
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Start();
				AITEST_EQUAL("Start should complete with Running", Status, EStateTreeRunStatus::Running);
				AITEST_TRUE(TEXT("In correct states"), Exec.ExpectInActiveStates("Tree1StateRoot", "Tree1State1", "Tree1State2"));

				AITEST_TRUE(TEXT("Start should EnterState"), Exec.Expect("Tree1GlobalTask1", TEXT("EnterState0"))
					.Then("Tree1GlobalTask2", TEXT("EnterState0"))
					.Then("Tree1RootTask1", TEXT("EnterState0"))
					.Then("Tree1RootTask2", TEXT("EnterState0"))
					.Then("Tree1State1Task1", TEXT("EnterState0"))
					.Then("Tree1State1Task2", TEXT("EnterState0"))
					.Then("Tree1State2Task1", TEXT("EnterState0"))
					.Then("Tree1State2Task2", TEXT("EnterState0")));
				Exec.LogClear();
			}
			// Test that everything tick and there are no transitions.
			{
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Tick(0.1f);
				AITEST_EQUAL("Tick should complete with Running", Status, EStateTreeRunStatus::Running);
				AITEST_TRUE(TEXT("In correct states"), Exec.ExpectInActiveStates("Tree1StateRoot", "Tree1State1", "Tree1State2"));

				AITEST_TRUE(TEXT("Start should Tick"), Exec.Expect("Tree1GlobalTask1", TEXT("Tick0"))
					.Then("Tree1GlobalTask2", TEXT("Tick0"))
					.Then("Tree1RootTask1", TEXT("Tick0"))
					.Then("Tree1RootTask2", TEXT("Tick0"))
					.Then("Tree1State1Task1", TEXT("Tick0"))
					.Then("Tree1State1Task2", TEXT("Tick0"))
					.Then("Tree1State2Task1", TEXT("Tick0"))
					.Then("Tree1State2Task2", TEXT("Tick0")));
				Exec.LogClear();
			}
			// Test Weak::FinishTask outside of the tick.
			WeakContext.ContextTree1RootTask2.FinishTask(WeakContext.TaskTree1RootTask2, EStateTreeFinishTaskType::Succeeded);
			{
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Tick(0.1f);
				AITEST_EQUAL("Tick should complete with Running", Status, EStateTreeRunStatus::Running);
				AITEST_TRUE(TEXT("In correct states"), Exec.ExpectInActiveStates("Tree1StateRoot", "Tree1State1", "Tree1State2"));

				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1GlobalTask1", TEXT("Tick0"))
					.Then("Tree1GlobalTask2", TEXT("Tick0"))
					.Then("Tree1State2Task2", TEXT("ExitState0"))
					.Then("Tree1State2Task1", TEXT("ExitState0"))
					.Then("Tree1State1Task2", TEXT("ExitState0"))
					.Then("Tree1State1Task1", TEXT("ExitState0"))
					.Then("Tree1RootTask2", TEXT("ExitState0"))
					.Then("Tree1RootTask1", TEXT("ExitState0"))
					.Then("Tree1RootTask1", TEXT("EnterState0"))
					.Then("Tree1RootTask2", TEXT("EnterState0"))
					.Then("Tree1State1Task1", TEXT("EnterState0"))
					.Then("Tree1State1Task2", TEXT("EnterState0"))
					.Then("Tree1State2Task1", TEXT("EnterState0"))
					.Then("Tree1State2Task2", TEXT("EnterState0")));
				AITEST_TRUE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1RootTask1", TEXT("Tick0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1RootTask2", TEXT("Tick0")));
				AITEST_TRUE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State1Task1", TEXT("Tick0")));
				AITEST_TRUE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State1Task2", TEXT("Tick0")));
				AITEST_TRUE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task1", TEXT("Tick0")));
				AITEST_TRUE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task2", TEXT("Tick0")));
				Exec.LogClear();
			}
			// Test Weak::FinishTask of a task after the current task, during the tick tasks. Complete with Failure. The following task should not run.
			{
				WeakContext.bWhen_TaskTree1State1Task1_Finish_TaskTree1State1Task2 = true;
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Tick(0.1f);
				AITEST_EQUAL("Tick should complete with Running", Status, EStateTreeRunStatus::Running);
				AITEST_TRUE(TEXT("In correct states"), Exec.ExpectInActiveStates("Tree1StateRoot", "Tree1State1", "Tree1State2"));

				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1GlobalTask1", TEXT("Tick0"))
					.Then("Tree1GlobalTask2", TEXT("Tick0"))
					.Then("Tree1RootTask1", TEXT("Tick0"))
					.Then("Tree1RootTask2", TEXT("Tick0"))
					.Then("Tree1State1Task1", TEXT("Tick0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State1Task2", TEXT("Tick0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task1", TEXT("Tick0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task2", TEXT("Tick0")));
				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1State2Task2", TEXT("ExitState0"))
					.Then("Tree1State2Task1", TEXT("ExitState0"))
					.Then("Tree1State1Task2", TEXT("ExitState0"))
					.Then("Tree1State1Task2", TEXT("EnterState0"))
					.Then("Tree1State2Task1", TEXT("EnterState0"))
					.Then("Tree1State2Task2", TEXT("EnterState0")));
				Exec.LogClear();
				WeakContext.bWhen_TaskTree1State1Task1_Finish_TaskTree1State1Task2 = false;
			}
			// Test Weak::FinishTask of a task before the current task, during the tick tasks.
			{
				WeakContext.bWhen_TaskTree1State1Task2_Finish_TaskTree1State1Task1 = true;
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Tick(0.1f);
				AITEST_EQUAL("Tick should complete with Running", Status, EStateTreeRunStatus::Running);
				AITEST_TRUE(TEXT("In correct states"), Exec.ExpectInActiveStates("Tree1StateRoot", "Tree1State1", "Tree1State2"));

				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1GlobalTask1", TEXT("Tick0"))
					.Then("Tree1GlobalTask2", TEXT("Tick0"))
					.Then("Tree1RootTask1", TEXT("Tick0"))
					.Then("Tree1RootTask2", TEXT("Tick0"))
					.Then("Tree1State1Task1", TEXT("Tick0"))
					.Then("Tree1State1Task2", TEXT("Tick0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task1", TEXT("Tick0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task2", TEXT("Tick0")));
				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1State2Task2", TEXT("ExitState0"))
					.Then("Tree1State2Task1", TEXT("ExitState0"))
					.Then("Tree1State1Task2", TEXT("ExitState0"))
					.Then("Tree1State1Task2", TEXT("EnterState0"))
					.Then("Tree1State2Task1", TEXT("EnterState0"))
					.Then("Tree1State2Task2", TEXT("EnterState0")));
				Exec.LogClear();
				WeakContext.bWhen_TaskTree1State1Task2_Finish_TaskTree1State1Task1 = false;
			}
			// Test Weak::FinishTask of a global task, during the global tick tasks.
			{
				WeakContext.bWhen_Tree1GlobalTask1_Finish_Tree1GlobalTask2 = true;
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Tick(0.1f);
				AITEST_EQUAL("Tick should complete with Running", Status, EStateTreeRunStatus::Failed);
				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1GlobalTask1", TEXT("Tick0"))
					.Then("Tree1State2Task2", TEXT("ExitState0"))
					.Then("Tree1State2Task1", TEXT("ExitState0"))
					.Then("Tree1State1Task2", TEXT("ExitState0"))
					.Then("Tree1GlobalTask2", TEXT("ExitState0"))
					.Then("Tree1GlobalTask1", TEXT("ExitState0")));
				AITEST_FALSE(TEXT("FinishTask should not Tick"), Exec.Expect("Tree1State2Task1", TEXT("Tick0")));
				Exec.LogClear();
				WeakContext.bWhen_Tree1GlobalTask1_Finish_Tree1GlobalTask2 = false;
			}
			// Finished global task stop the execution. Reset the execution.
			{
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				Exec.Stop();
				Exec.Start();
				Exec.LogClear();
			}
			// Test Weak::FinishTask of global task, during the tick tasks.
			{
				WeakContext.bWhen_TaskTree1State1Task2_Finish_Tree1GlobalTask2 = true;
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				EStateTreeRunStatus Status = Exec.Tick(0.1f);
				AITEST_EQUAL("Tick should complete with Failed", Status, EStateTreeRunStatus::Failed);

				AITEST_TRUE(TEXT("Tick should Tick"), Exec.Expect("Tree1GlobalTask1", TEXT("Tick0"))
					.Then("Tree1State1Task2", TEXT("Tick0")));
				AITEST_TRUE(TEXT("Tick should exit"), Exec.Expect("Tree1State2Task2", TEXT("ExitState0"))
					.Then("Tree1GlobalTask1", TEXT("ExitState0")));
				Exec.LogClear();
				WeakContext.bWhen_TaskTree1State1Task2_Finish_Tree1GlobalTask2 = false;
			}

			{
				FTestStateTreeExecutionContext Exec(StateTree1, StateTree1, InstanceData);
				Exec.Stop();
			}
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FStateTreeTest_WeakContext_FinishTask, "System.StateTree.WeakContext.FinishTask");

} // namespace UE::StateTree::Tests

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
