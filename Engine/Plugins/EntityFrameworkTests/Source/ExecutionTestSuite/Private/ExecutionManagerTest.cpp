// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionManager.h"
#include "ExecutionManagerTestUtils.h"
#include "EntityTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

#define LOCTEXT_NAMESPACE "ExecutionManagerTest"

namespace FExecutionManagerTest
{

//----------------------------------------------------------------------//
// Test Setup
//----------------------------------------------------------------------//
#define EXECUTION_MANAGER_TEST_HARNESS \
	FExecutionManager*	ExecutionManager = new FExecutionManager();\
	check(ExecutionManager);                                       \
	UExecTestObject*	Obj = NewObject<UExecTestObject>();        \
	UExecTestObject*	Obj2 = NewObject<UExecTestObject>();       \
	UExecTestObject*	Obj3 = NewObject<UExecTestObject>();       \
	ON_SCOPE_EXIT{ delete ExecutionManager; };

//----------------------------------------------------------------------//
// Tests
//----------------------------------------------------------------------//
	BEGIN_DEFINE_SPEC(FExecutionManagerTestFixture, "ExecutionManager", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FExecutionManagerTestFixture)

	void FExecutionManagerTestFixture::Define()
	{
		Describe("Object", [this]()
		{
			It("AddAndExec", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
				FUpdateConnector Connector = ExecutionManager->RegisterObject(Obj,  &UExecTestObject::Update, Deps);
				ExecutionManager->Execute();
				ExecutionManager->Unregister(Connector);

				ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, true);
			});

			It("AddAndExecMulti", [this]()
				{
					EXECUTION_MANAGER_TEST_HARNESS
					FUpdateDependencies Deps;
					bool bHasRun = false;

					// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
					FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj, &UExecTestObject::Update, Deps);
					FUpdateConnector Obj2C = ExecutionManager->RegisterObject(Obj2, &UExecTestObject::Update, Deps);
					FUpdateConnector Obj3C = ExecutionManager->RegisterObject(Obj3, &UExecTestObject::Update, Deps);
					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj2->bHasRun, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj3->bHasRun, true);

					ExecutionManager->Unregister(Obj2C);

					Obj->bHasRun = false;
					Obj2->bHasRun = false;
					Obj3->bHasRun = false;

					ExecutionManager->Execute();
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have not executed"), Obj2->bHasRun, false);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj3->bHasRun, true);

					ExecutionManager->Unregister(ObjC);
					Obj->bHasRun = false;
					Obj2->bHasRun = false;
					Obj3->bHasRun = false;

					ExecutionManager->Execute();

					ExecutionManager->Unregister(ObjC);
					ExecutionManager->Unregister(Obj2C);
					ExecutionManager->Unregister(Obj3C);

					Obj->bHasRun = false;
					Obj2->bHasRun = false;
					Obj3->bHasRun = false;

					ExecutionManager->Execute();

					// make sure reregistration works but doesn't dangle anything
					ObjC = ExecutionManager->RegisterObject(Obj, &UExecTestObject::Update, Deps);
					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj2->bHasRun, false);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj3->bHasRun, false);

					ExecutionManager->Unregister(ObjC);

				});

			It("AddAndExecMultiWithDependencies", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				bool bHasRun = false;

				// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
				FUpdateConnector SyncC = ExecutionManager->RegisterSyncNode(FName("Sync"), false, FUpdateDependencies());

				Deps.RunAfter.Add(SyncC);
				FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj, &UExecTestObject::Update, Deps);
				FUpdateConnector Obj2C = ExecutionManager->RegisterObject(Obj2, &UExecTestObject::Update, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, true);
				ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj2->bHasRun, true);

				ExecutionManager->Unregister(SyncC);
				ExecutionManager->Unregister(ObjC);
				ExecutionManager->Unregister(Obj2C);
			});

			It("AddAndExecMultiWithDivergingPreDependencies", [this]()
				{
					EXECUTION_MANAGER_TEST_HARNESS
					FUpdateDependencies Deps;
					bool bHasRun = false;

					// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
					FUpdateConnector SyncC = ExecutionManager->RegisterSyncNode(FName("Sync"), true, FUpdateDependencies());
					FUpdateConnector SyncC2 = ExecutionManager->RegisterSyncNode(FName("Sync"), true, FUpdateDependencies());

					Deps.RunAfter.Add(SyncC);
					FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj, &UExecTestObject::Update, Deps);

					Deps.Clear();
					Deps.RunAfter.Add(SyncC2);
					FUpdateConnector Obj2C = ExecutionManager->RegisterObject(Obj2, &UExecTestObject::Update, Deps);

					ExecutionManager->Signal(SyncC);
					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj2->bHasRun, false);

					// to force a reorder
					FUpdateConnector SyncC3 = ExecutionManager->RegisterSyncNode(FName("Sync"), true, FUpdateDependencies());

					Obj->bHasRun = false;
					ExecutionManager->Signal(SyncC2);
					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj->bHasRun, false);
					ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), Obj2->bHasRun, true);
					Obj2->bHasRun = false;

					ExecutionManager->Unregister(SyncC);
					ExecutionManager->Unregister(SyncC2);
					ExecutionManager->Unregister(SyncC3);
					ExecutionManager->Unregister(ObjC);
					ExecutionManager->Unregister(Obj2C);
				});

			It("AddSyncNodeWhileExecuting", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;

				// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
				FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj,  &UExecTestObject::Update, Deps);

				FUpdateConnector SyncC;
				Obj->Lambda = [ExecutionManager, &SyncC, &Deps](){
					SyncC = ExecutionManager->RegisterSyncNode(FName("Sync"), false, Deps);
				};
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the sync to have been connected"), SyncC.IsConnected(), true);

				ExecutionManager->Unregister(SyncC);
				ExecutionManager->Unregister(ObjC);
			});

			It("AddFunctionWhileExecuting", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;

				// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
				FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj,  &UExecTestObject::Update, Deps);

				FUpdateConnector Function1;
				Obj->Lambda = [ExecutionManager, &Function1, &Deps](){
					Function1 = ExecutionManager->RegisterFunction([](float DT){}, Deps);
				};
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the sync to have been connected"), Function1.IsConnected(), true);

				ExecutionManager->Unregister(Function1);
				ExecutionManager->Unregister(ObjC);
			});

			It("AddContinutationWhileExecuting", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;

				// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
				FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj,  &UExecTestObject::Update, Deps);

				FUpdateConnector Continuation1;
				Obj->Lambda = [ExecutionManager, &Continuation1, &Deps](){
					Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				};
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the sync to have been connected"), Continuation1.IsConnected(), true);

				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(ObjC);
			});

			It("RemoveUpdateWhileExecuting", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;

				// @todo-ec: TDelegate uses a virtual to do work around the various types of bindings, we could type erase using a lambda for direct call + lambda for loop-call over a range, to verify
				FUpdateConnector ObjC = ExecutionManager->RegisterObject(Obj,  &UExecTestObject::Update, Deps);
				FUpdateConnector Obj2C = ExecutionManager->RegisterObject(Obj2,  &UExecTestObject::Update, Deps);

				Obj->Lambda = [ExecutionManager, &Obj2C, &Deps](){
					ExecutionManager->Unregister(Obj2C);
				};
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the sync to have been connected"), Obj2C.IsConnected(), false);

				ExecutionManager->Unregister(ObjC);
			});
		});

		Describe("Function", [this]()
		{
			It("AddAndExec", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				bool bHasRun = false;

				FUpdateConnector Connector = ExecutionManager->RegisterFunction([&bHasRun](float DT)
				{
					bHasRun = true;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the function to have executed"), bHasRun, true);

				ExecutionManager->Unregister(Connector);
				bHasRun = false;
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting the function to have not executed"), bHasRun, false);

			});

			It("AddSimpleSequenceAndExec", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 3 -> 1 -> 2

				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func1Order = ExecutionOrder++;
					}, Deps);


				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Connector1);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func3Order = ExecutionOrder++;
					}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 1st"), Func3Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 2nd"), Func1Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);

			});

			It("AddSimpleGraphAndExec", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;
				int  Func4Order = 0;

				// 3 -> 1  ----> 2
				//   |           ^
				//	 +-> 4-------+
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func1Order = ExecutionOrder++;
					}, Deps);


				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Connector1);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func3Order = ExecutionOrder++;
					}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector3);
				Deps.RunBefore.Add(Connector2);
				FUpdateConnector Connector4 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func4Order = ExecutionOrder++;
					}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 1st"), Func3Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 2nd"), Func1Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function4 to be executed 3rd"), Func4Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 4th"), Func2Order, 4);

				//////////
				ExecutionOrder = 1;
				Func1Order = 0;
				Func2Order = 0;
				Func3Order = 0;
				Func4Order = 0;

				ExecutionManager->Unregister(Connector4);
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 1st"), Func3Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 2nd"), Func1Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function4 to not be executed"), Func4Order, 0);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
			});
		});

		Describe("InGraphSignalable", [this]()
		{
			It("Taken", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// 1 ---(signalable)---> 2
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Signalables.Add(Connector2);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						ExecutionManager->Signal(Connector2);
						Func1Order = ExecutionOrder++;
					}, Deps);


				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
			});

			It("NotTaken", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// 1 -> 2
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Signalables.Add(Connector2);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						//ExecutionManager->Signal(Connector2);
						Func1Order = ExecutionOrder++;
					}, Deps);


				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to not be executed"), Func2Order, 0);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);

			});
		});

		Describe("OutOfGraphSignalable", [this]()
		{
			It("Taken", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// sync -> 2
				//
				// 1

				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector SyncConnector = ExecutionManager->RegisterSyncNode("SignalableSync", true, Deps);

				Deps.RunAfter.Add(SyncConnector);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Clear();
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						ExecutionManager->Signal(SyncConnector);
						Func1Order = ExecutionOrder++;
					}, Deps);

				//@todo-ec: Decides if the adjoint graph formed by SyncConnector->Connector2 is automatically run a the
				//end of the execution or if we automatically drain all ready graphs
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(SyncConnector);
			});

			It("NotTaken", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// sync -> 2
				//
				// 1

				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector SyncConnector = ExecutionManager->RegisterSyncNode("SignalableSync", true, Deps);

				Deps.RunAfter.Add(SyncConnector);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Clear();
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						//ExecutionManager->Signal(SyncConnector);
						Func1Order = ExecutionOrder++;
					}, Deps);


				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to not be executed"), Func2Order, 0);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(SyncConnector);
			});

			It("Partial", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				//				   sync4 -> 3
				//       				    ^
				// sync1 -> 2 ---> sync3 ---|
				//			^
				// sync2 ---|
				//
				// 1


				//				   LocalC --> 3 -> GlobalC
				//       				      ^
				// LocalA  -> 2 -> GlobalA ---|
				//			  ^
				// GlobalB ---|
				//
				// 1

				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				FUpdateConnector SyncConnector1 = ExecutionManager->RegisterSyncNode("Sync1", true, Deps);
				FUpdateConnector SyncConnector2 = ExecutionManager->RegisterSyncNode("Sync2", true, Deps);
				FUpdateConnector SyncConnector3 = ExecutionManager->RegisterSyncNode("Sync3", true, Deps);
				FUpdateConnector SyncConnector4 = ExecutionManager->RegisterSyncNode("Sync4", true, Deps);

				Deps.RunAfter.Add(SyncConnector1);
				Deps.RunAfter.Add(SyncConnector2);
				Deps.RunBefore.Add(SyncConnector3);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);
				Deps.Clear();

				Deps.RunAfter.Add(SyncConnector3);
				Deps.RunAfter.Add(SyncConnector4);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func3Order = ExecutionOrder++;
					}, Deps);
				Deps.Clear();

				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						ExecutionManager->Signal(SyncConnector1);
						Func1Order = ExecutionOrder++;
					}, Deps);

				//@todo-ec: Decides if the adjoint graph formed by SyncConnector->Connector2 is automatically run a the
				//end of the execution or if we automatically drain all ready graphs
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3nd"), Func3Order, 3);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(SyncConnector1);
				ExecutionManager->Unregister(SyncConnector2);
				ExecutionManager->Unregister(SyncConnector3);
				ExecutionManager->Unregister(SyncConnector4);
			});
		});

		Describe("PostRegistrationChanges", [this]()
		{
			It("RunAfter", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector Connector = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->RunAfter(Connector, Connector2);
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 1st"), Func2Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 2nd"), Func1Order, 2);

				ExecutionManager->Unregister(Connector);
				ExecutionManager->Unregister(Connector2);
			});

			It("RunAfterAlreadyInGraph", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector Connector = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func1Order = ExecutionOrder++;
					}, Deps);

				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func2Order = ExecutionOrder++;
					}, Deps);

				ExecutionManager->Execute();

				ExecutionOrder = 1;
				Func1Order = 0;
				Func2Order = 0;

				ExecutionManager->RunAfter(Connector, Connector2);
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 1st"), Func2Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 2nd"), Func1Order, 2);

				ExecutionManager->Unregister(Connector);
				ExecutionManager->Unregister(Connector2);
			});

			It("DuplicateRunAfter", [this]()
				{
					EXECUTION_MANAGER_TEST_HARNESS
					FUpdateDependencies Deps;\
					int  ExecutionOrder = 1;
					int  Func1Order = 0;
					int  Func2Order = 0;

					FUpdateConnector Connector = ExecutionManager->RegisterFunction([&](float DT)
						{
							Func1Order = ExecutionOrder++;
						}, Deps);


					Deps.RunBefore.Add(Connector);
					FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
						{
							Func2Order = ExecutionOrder++;
						}, Deps);
					
					ExecutionManager->RunAfter(Connector, Connector2);
					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 1st"), Func2Order, 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 2nd"), Func1Order, 2);

					ExecutionManager->Unregister(Connector);

					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed"), Func2Order, 3);
					ENTITY_TEST_EQUAL(TEXT("Expecting function1 to not be executed"), Func1Order, 2);

					ExecutionManager->Unregister(Connector2);
				});

			It("IsSignaledOnUnbuiltGraph", [this]()
				{
					EXECUTION_MANAGER_TEST_HARNESS
					// sync ---> 2
					FUpdateDependencies Deps;
					int  ExecutionOrder = 1;
					int  Func1Order = 0;
					
					FUpdateConnector SyncC = ExecutionManager->RegisterSyncNode(FName("Sync"), true, FUpdateDependencies());

					Deps.RunAfter.Add(SyncC);
					FUpdateConnector Connector = ExecutionManager->RegisterFunction([&](float DT)
						{
							Func1Order = ExecutionOrder++;
						}, Deps);
								
					bool bIsSignaled = ExecutionManager->IsSignaled(SyncC);
					bool bConnectorIsSignaled = ExecutionManager->IsSignaled(Connector);

					ENTITY_TEST_EQUAL(TEXT("Expecting SyncC not to be signaled "), bIsSignaled, false);
					ENTITY_TEST_EQUAL(TEXT("Expecting Connector not to be signaled "), bConnectorIsSignaled, false);

					ExecutionManager->Signal(SyncC);
					bIsSignaled = ExecutionManager->IsSignaled(SyncC);
					bConnectorIsSignaled = ExecutionManager->IsSignaled(Connector);

					ENTITY_TEST_EQUAL(TEXT("Expecting SyncC to be signaled "), bIsSignaled, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting Connector to be signaled "), bConnectorIsSignaled, true);

					ExecutionManager->Execute();

					ExecutionManager->Signal(SyncC);
					bIsSignaled = ExecutionManager->IsSignaled(SyncC);
					bConnectorIsSignaled = ExecutionManager->IsSignaled(Connector);

					ENTITY_TEST_EQUAL(TEXT("Expecting SyncC to be signaled "), bIsSignaled, true);
					ENTITY_TEST_EQUAL(TEXT("Expecting Connector to be signaled "), bConnectorIsSignaled, true);

					ExecutionManager->Unregister(SyncC);
					ExecutionManager->Unregister(Connector);

				});
		});

		Describe("ChangesDuringExecution", [this]()
		{
			It("RegistrationWithDependencies", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 1 -> 2
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector3;

				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Deps.Clear();
					Deps.RunAfter.Add(Connector2);
					Connector3 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func3Order = ExecutionOrder++;
					}, Deps);

					Func2Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to not be executed"), Func3Order, 0);

				// Graph is now...
				// 1 -> 2 -> 3

				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 5);


				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
			});

			It("RegistrationWithDependenciesAndUnregistrationOnPendingRegister", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 1 -> 2
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector3;

				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Deps.Clear();
					Deps.RunAfter.Add(Connector2);
					Connector3 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func3Order = ExecutionOrder++;
					}, Deps);

					Func2Order = ExecutionOrder++;
				}, Deps);

				// Add a continuation to prevent ExecutionManager from thinking all graphs are ran and that it can execute the pending ops in the Execute() call
				Deps.Clear();
				Deps.RunAfter.Add(Connector2);
				FUpdateConnector Continuation = ExecutionManager->RegisterContinuation(FName("Continuation"), Deps);

				// 1 -> 2 -> C

				ExecutionManager->Execute();

				// 1 -> 2 +--> C
				//        |--> 3
				
				// continue to null out the suspended node in the execution graph (to ensure unregister goes in the suspended ops, because it has a pending register not because we have suspended graphs)
				ExecutionManager->Continue(Continuation);
				ExecutionManager->Unregister(Connector3);

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to not be executed"), Func3Order, 0);


				// Graph is now...
				// 1 -> 2 -> C

				ExecutionManager->Execute();
				ExecutionManager->Continue(Continuation);

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to not be executed"), Func3Order, 0);


				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Continuation);
			});

			It("RegistrationWithDependenciesObjectNode", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;
				int	 Func4Order = 0;

				// 1 -> 2
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector3;

				Obj->Lambda = [&Func3Order, &ExecutionOrder]()
				{
					Func3Order = ExecutionOrder++;
				};

				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					if (Func2Order == 0)
					{
						Deps.Clear();
						Deps.RunAfter.Add(Connector2);
						Connector3 = ExecutionManager->RegisterObject(Obj,  &UExecTestObject::Update, Deps);
					}

					Func2Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to not be executed"), Func3Order, 0);

				// Graph is now...
				// 1 -> 2 -> 3

				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 5);


				Obj2->Lambda = [&Func4Order, &ExecutionOrder]()
				{
					Func4Order = ExecutionOrder++;
				};

				Deps.Clear();
				Deps.RunAfter.Add(Connector2);
				FUpdateConnector Connector4;
				Connector4 = ExecutionManager->RegisterObject(Obj2,  &UExecTestObject::Update, Deps);

				// Graph is now...
				// 1 -> 2 +-> 3
				//		  |
				//		  |-> 4

				// This assertion is only valid until we change the internal behavior of the ExecutionManager, but it's important for now
				ENTITY_TEST_NOT_EQUAL(TEXT("Expecting connector3 and connetor4 to have different nodes"), FExecutionTestUtils::GetNodeFromConnector(Connector3), FExecutionTestUtils::GetNodeFromConnector(Connector4));

				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 6);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 7);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 8);
				ENTITY_TEST_EQUAL(TEXT("Expecting function4 to be executed 4th"), Func4Order, 9);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector4);
			});

			It("DependenciesOnUnfinishedObjectNode", [this]()
				{
					EXECUTION_MANAGER_TEST_HARNESS
					FUpdateDependencies Deps;
					int  ExecutionOrder = 1;
					int  Func1Order = 0;
					int  Func2Order = 0;
					int  Func3Order = 0;
					int	 Func4Order = 0;

					// 1 -> 2 -> Cont1
					FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
						{
							Func1Order = ExecutionOrder++;
						}, Deps);

					FUpdateConnector Connector3;

					FUpdateConnector Continuation = ExecutionManager->RegisterContinuation("Cont1", Deps);

					Obj->Lambda = [&Func3Order, &ExecutionOrder]()
						{
							Func3Order = ExecutionOrder++;
						};					

					FUpdateConnector Connector4;

					Deps.RunAfter.Add(Connector1);
					Deps.RunBefore.Add(Continuation);
					FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
						{
							if (Func2Order == 0)
							{
								Deps.Clear();
								Deps.RunAfter.Add(Connector2);
								Deps.RunBefore.Add(Continuation);
								Connector3 = ExecutionManager->RegisterObject(Obj, &UExecTestObject::Update, Deps);
							}
						
							Func2Order = ExecutionOrder++;
						}, Deps);					

					ExecutionManager->Execute();

					Deps.Clear();
					Deps.RunAfter.Add(Connector3);
					Connector4 = ExecutionManager->RegisterFunction([&](float DT)
						{
							Func4Order = ExecutionOrder++;
						}, Deps);

					ExecutionManager->Continue(Continuation);

					ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
					ENTITY_TEST_EQUAL(TEXT("Expecting function3 to not be executed"), Func3Order, 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting function4 to not be executed"), Func3Order, 0);


					// Graph is now...
					// 1 -> 2 -> 3 -> Continuation
					//			   |
					//			   -> 4

					ExecutionManager->Execute();
					ExecutionManager->Continue(Continuation);
					ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 3);
					ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 4);
					ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 5);
					ENTITY_TEST_EQUAL(TEXT("Expecting function4 to be executed 4th"), Func4Order, 6);
					
					ExecutionManager->Unregister(Connector1);
					ExecutionManager->Unregister(Connector2);
					ExecutionManager->Unregister(Connector3);
					ExecutionManager->Unregister(Connector4);
					ExecutionManager->Unregister(Continuation);
				});

			It("SelfUnregistration", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 1 -> 2 -> 3

				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func1Order = ExecutionOrder++;
					}, Deps);


				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
					{
						ExecutionManager->Unregister(Connector2);
						Func2Order = ExecutionOrder++;
					}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
					{
						Func3Order = ExecutionOrder++;
					}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 3);

				// Graph is now...
				// 1 -> 3

				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to not be executed"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 2nd"), Func3Order, 5);


				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
			});

			It("SelfOrderChange", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 1 -> 2
				//	 -> 3

				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector3;
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					ExecutionManager->RunAfter(Connector2, Connector3);
					Func2Order = ExecutionOrder++;
				}, Deps);

				Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 3);

				// Graph is now...
				// 1 -> 3 -> 2

				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 2nd"), Func3Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
			});

			It("OtherUnregistration", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 1 -> 2 -> 3

				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector3;
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					ExecutionManager->Unregister(Connector3);
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector2);
				Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be not be executed"), Func3Order, 0);

				// Graph is now...
				// 1 -> 2

				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to not execute"), Func3Order, 0);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
			});

			It("UnregisterWhenSignaledBeforeExecute", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// sync -> 2
				//
				// 1

				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector SyncConnector = ExecutionManager->RegisterSyncNode("SignalableSync", true, Deps);

				Deps.RunAfter.Add(SyncConnector);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Signal(SyncConnector);
				ExecutionManager->Unregister(SyncConnector);
				ExecutionManager->Execute();

				ENTITY_TEST_NOT_EQUAL(TEXT("Expecting function1 to be executed"), Func1Order, 0);
				ENTITY_TEST_NOT_EQUAL(TEXT("Expecting function2 to be executed"), Func2Order, 0);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);

			});

			It("UnregisterWhenSignaledWhileExecuting", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// sync -> 2
				//
				// 1

				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;

				FUpdateConnector SyncConnector = ExecutionManager->RegisterSyncNode("SignalableSync", true, Deps);

				Deps.RunAfter.Add(SyncConnector);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					ExecutionManager->Signal(SyncConnector);
					ExecutionManager->Unregister(Connector2);

					Func1Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to not be executed"), Func2Order, 0);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(SyncConnector);
			});

			It("UnregistrationBeforeAContinuation", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				// Continuation1 -> Func1
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				
				
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				
				Deps.RunAfter.Add(Continuation1);
				FUpdateConnector Function1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);


				// 1st run is normal
				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ExecutionManager->Continue(Continuation1);
				ENTITY_TEST_EQUAL(TEXT("Function1 should have run"), Func1Order, 1);

				Func1Order = 0;

				// 2nd run we unregister while the continuation is pending
				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ExecutionManager->Unregister(Function1);
				ExecutionManager->Continue(Continuation1);
				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);	

				ExecutionManager->Unregister(Continuation1);				
			});

			It("UnregistrationOfASignaledNodeBeforeAContinuation", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				
				// Continuation1 -> Sync
				// SyncFunc -> Func1
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				
				
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);

				Deps.RunAfter.Add(Continuation1);
				FUpdateConnector Sync = ExecutionManager->RegisterSyncNode("Sync", true, Deps);
				
				Deps.Clear();
				FUpdateConnector SyncFunc = ExecutionManager->RegisterSyncNode("SyncFunc", true, Deps);
				
				Deps.Clear();
				Deps.RunAfter.Add(SyncFunc);
				FUpdateConnector Function1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);


				// 1st run is normal
				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ExecutionManager->Signal(SyncFunc);
				ExecutionManager->Continue(Continuation1);
				ENTITY_TEST_EQUAL(TEXT("Function1 should be executed"), Func1Order, 1);

				// 2nd run we unregister while the continuation is pending
				Func1Order = 0;
				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ExecutionManager->Signal(SyncFunc);
				ExecutionManager->Unregister(Function1);
				ExecutionManager->Continue(Continuation1);
				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);	

				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(SyncFunc);
				ExecutionManager->Unregister(Sync);
			});

		
		});

		Describe("UpdateIntervals", [this]()
		{
			It("OnFunction", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;

				FUpdateConnector Connector = ExecutionManager->RegisterFunction([&](float DT)
				{

					Func1Order = ExecutionOrder++;
				}, Deps);

				//@todo-ec: finish test

				ExecutionManager->Unregister(Connector);
			});
		});

		Describe("InvalidOperations", [this]()
		{
			It("FullCycle", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// 1 -> 2 -> 3 -> 1
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector2);
				Deps.RunBefore.Add(Connector1);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				AddExpectedError(TEXT("Cycle detected in Updates"));
				ExecutionManager->Execute();

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
			});

			It("SubCycle", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func0Order = 0;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				//      <-----cycle---->
				// 0 -> 1 -> 2 -> 3 -> 1
				FUpdateConnector Connector0 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func0Order = ExecutionOrder++;
				}, Deps);

				Deps.RunAfter.Add(Connector0);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector2);
				Deps.RunBefore.Add(Connector1);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				AddExpectedError(TEXT("Cycle detected in Updates"));
				ExecutionManager->Execute();

				ExecutionManager->Unregister(Connector0);
				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);

			});

			It("CycleOnPostModification", [this]()
			{
			});
		});

		Describe("Continuation", [this]()
		{
			It("SimpleSequence", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func2Order = 0;
				int  Func3Order = 0;

				// F1 -> C1 -> F2 -> C2 -> F3
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);

				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3rd"), Func3Order, 3);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
			});

			It("ParallelSequence", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// F1 -> C1 ->  F2  -> C2 ->  F3
				//     ^    |        ^    |
				// F11-+    +-> F21 -+    +-> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_TRUE(TEXT("Expecting function1 to be executed 1st or second"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Expecting function11 to be executed 2nd"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_TRUE(TEXT("Expecting function2 to be executed 3rd or 4th"), Func2Order == 3 || Func2Order == 4);
				ENTITY_TEST_TRUE(TEXT("Expecting function21 to be executed 3rd or 4th"), Func21Order == 3 || Func21Order == 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function2 should not have run again"), Func2Order == 3 || Func2Order == 4);
				ENTITY_TEST_TRUE(TEXT("Function21 should not have run again"), Func21Order == 3 || Func21Order == 4);
				ENTITY_TEST_TRUE(TEXT("Expecting function3 to be executed 5th or 6th"), Func3Order == 5 || Func3Order == 6);
				ENTITY_TEST_TRUE(TEXT("Expecting function3 to be executed 5th or 6th"), Func31Order == 5 || Func31Order == 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
			});

			It("FullParallelSequence", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// F1  -> C1  -> F2  -> C2  -> F3
				//
				// F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation11);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_TRUE(TEXT("Expecting function1 to be executed 1st or 2nd"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Expecting function11 to be executed 1st or 2nd"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 4th"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 5th"), Func31Order, 5);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 6th"), Func3Order, 6);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not have run again"), Func31Order, 5);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("FullParallelSequence2", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// F1  -> C1  -> F2  -> C2  -> F3
				//
				// F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation11);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);


				ExecutionManager->Execute();

				ENTITY_TEST_TRUE(TEXT("Expecting function1 to be executed 1st or 2nd"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Expecting function11 to be executed 1st or 2nd"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 4th"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 5th"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 6th"), Func31Order, 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("SimpleSequenceWithSignalable", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// F1 -> C1 -> F2 -> C2 -> F3
				//  |           |           |
				//  V           |           |
				// S1 -> F11    V           |
				//             S2 -> F21    V
				//                         S3 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);

				FUpdateConnector Sync1 = ExecutionManager->RegisterSyncNode( TEXT("Sync1"), /*bSignalable*/true, Deps);
				FUpdateConnector Sync2 = ExecutionManager->RegisterSyncNode(TEXT("Sync2"), /*bSignalable*/true, Deps);
				FUpdateConnector Sync3 = ExecutionManager->RegisterSyncNode(TEXT("Sync3"), /*bSignalable*/true, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
					ExecutionManager->Signal(Sync1);
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Sync1);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
					ExecutionManager->Signal(Sync2);
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Sync2);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
					ExecutionManager->Signal(Sync3);
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Sync3);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function11 to be executed 2nd"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 4th"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 5th"), Func3Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 6th"), Func31Order, 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Sync1);
				ExecutionManager->Unregister(Sync2);
				ExecutionManager->Unregister(Sync3);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
			});

			It("ParallelSignalableSequence", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// F1  -> C1  -> F2  -> C2  -> F3
				//  |
				//	V
				// S1 - > F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				FUpdateConnector Sync1 = ExecutionManager->RegisterSyncNode(TEXT("Sync1"), /*bSignalable*/true, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
					ExecutionManager->Signal(Sync1);
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Sync1);
				Deps.RunBefore.Add(Continuation11);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function11 to be executed 2nd"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 4th"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 5th"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 6th"), Func31Order, 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Sync1);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("ParallelSignalableSequence2", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// F1  -> C1  -> F2  -> C2  -> F3
				//  |
				//	V
				// S1 - > F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				FUpdateConnector Sync1 = ExecutionManager->RegisterSyncNode(TEXT("Sync1"), /*bSignalable*/true, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
					ExecutionManager->Signal(Sync1);
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Sync1);
				Deps.RunBefore.Add(Continuation11);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function11 to be executed 2nd"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 3rd"), Func21Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 4th"), Func31Order, 4);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 5th"), Func2Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not have run again"), Func31Order, 4);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 6th"), Func3Order, 6);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not have run again"), Func31Order, 4);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Sync1);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("FullSignalableParallelSequence", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// S1 -> F1  -> C1  -> F2  -> C2  -> F3
				//
				// S11 -> F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				FUpdateConnector Sync1 = ExecutionManager->RegisterSyncNode(TEXT("Sync1"), /*bSignalable*/true, Deps);
				FUpdateConnector Sync11 = ExecutionManager->RegisterSyncNode(TEXT("Sync11"), /*bSignalable*/true, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				Deps.RunAfter.Add(Sync1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation11);
				Deps.RunAfter.Add(Sync11);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Signal(Sync1);
				ExecutionManager->Signal(Sync11);
				ExecutionManager->Execute(); // Should we allow calling execute more than once per frame?

				ENTITY_TEST_TRUE(TEXT("Expecting function1 to be executed 1st or 2nd"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Expecting function11 to be executed 1st or 2nd"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 4th"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 5th"), Func31Order, 5);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 6th"), Func3Order, 6);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not have run again"), Func31Order, 5);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Sync1);
				ExecutionManager->Unregister(Sync11);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("FullSignalableParallelSequence2", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// S1 -> F1  -> C1  -> F2  -> C2  -> F3
				//
				// S11 -> F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				FUpdateConnector Sync1 = ExecutionManager->RegisterSyncNode(TEXT("Sync1"), /*bSignalable*/true, Deps);
				FUpdateConnector Sync11 = ExecutionManager->RegisterSyncNode(TEXT("Sync11"), /*bSignalable*/true, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				Deps.RunAfter.Add(Sync1);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation11);
				Deps.RunAfter.Add(Sync11);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Signal(Sync1);
				ExecutionManager->Signal(Sync11);
				ExecutionManager->Execute(); // Should we allow calling execute more than once per frame?

				ENTITY_TEST_TRUE(TEXT("Expecting function1 to be executed 1st or 2nd"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Expecting function11 to be executed 1st or 2nd"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 4th"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 5th"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_TRUE(TEXT("Function1 should not have run again"), Func1Order == 1 || Func1Order == 2);
				ENTITY_TEST_TRUE(TEXT("Function11 should not have run again"), Func11Order == 1 || Func11Order == 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 6th"), Func31Order, 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Sync1);
				ExecutionManager->Unregister(Sync11);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("FullParallelSequenceStartWithContinuation", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// C0 -> F1  -> C1  -> F2  -> C2  -> F3
				//
				// C01 -> F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation0 = ExecutionManager->RegisterContinuation("Cont0", Deps);
				FUpdateConnector Continuation01 = ExecutionManager->RegisterContinuation("Cont01", Deps);
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				Deps.RunAfter.Add(Continuation0);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation11);
				Deps.RunAfter.Add(Continuation01);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation0);

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation01);

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function11 to be executed 2nd"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 3rd"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 4th"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 5th"), Func31Order, 5);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 6th"), Func3Order, 6);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not have run again"), Func31Order, 5);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Continuation0);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation01);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});

			It("FullParallelSequenceStartWithContinuation2", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int  ExecutionOrder = 1;
				int  Func1Order = 0;
				int  Func11Order = 0;
				int  Func2Order = 0;
				int  Func21Order = 0;
				int  Func3Order = 0;
				int  Func31Order = 0;

				// C0 -> F1  -> C1  -> F2  -> C2  -> F3
				//
				// C01 -> F11 -> C11 -> F21 -> C21 -> F31
				FUpdateConnector Continuation0 = ExecutionManager->RegisterContinuation("Cont0", Deps);
				FUpdateConnector Continuation01 = ExecutionManager->RegisterContinuation("Cont01", Deps);
				FUpdateConnector Continuation1 = ExecutionManager->RegisterContinuation("Cont1", Deps);
				FUpdateConnector Continuation2 = ExecutionManager->RegisterContinuation("Cont2", Deps);
				FUpdateConnector Continuation11 = ExecutionManager->RegisterContinuation("Cont11", Deps);
				FUpdateConnector Continuation21 = ExecutionManager->RegisterContinuation("Cont21", Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation1);
				Deps.RunAfter.Add(Continuation0);
				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunBefore.Add(Continuation11);
				Deps.RunAfter.Add(Continuation01);
				FUpdateConnector Connector11 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func11Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation1);
				Deps.RunBefore.Add(Continuation2);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation11);
				Deps.RunBefore.Add(Continuation21);
				FUpdateConnector Connector21 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func21Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation2);
				FUpdateConnector Connector3 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func3Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Continuation21);
				FUpdateConnector Connector31 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func31Order = ExecutionOrder++;
				}, Deps);


				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Function1 should not be executed"), Func1Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation0);

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not be executed"), Func2Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation1);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function2 to be executed 2nd"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not be executed"), Func3Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation2);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not be executed"), Func11Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting function3 to be executed 3th"), Func3Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation01);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting function11 to be executed 4th"), Func11Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not be executed"), Func21Order, 0);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation11);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting function21 to be executed 5th"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Function31 should not be executed"), Func31Order, 0);

				ExecutionManager->Continue(Continuation21);

				ENTITY_TEST_EQUAL(TEXT("Function1 should not have run again"), Func1Order, 1);
				ENTITY_TEST_EQUAL(TEXT("Function11 should not have run again"), Func11Order, 4);
				ENTITY_TEST_EQUAL(TEXT("Function2 should not have run again"), Func2Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Function21 should not have run again"), Func21Order, 5);
				ENTITY_TEST_EQUAL(TEXT("Function3 should not have run again"), Func3Order, 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting function31 to be executed 6th"), Func31Order, 6);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector11);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Connector21);
				ExecutionManager->Unregister(Connector3);
				ExecutionManager->Unregister(Connector31);
				ExecutionManager->Unregister(Continuation0);
				ExecutionManager->Unregister(Continuation1);
				ExecutionManager->Unregister(Continuation2);
				ExecutionManager->Unregister(Continuation01);
				ExecutionManager->Unregister(Continuation11);
				ExecutionManager->Unregister(Continuation21);
			});
		});

		Describe("PendingRemoval", [this]()
		{
			// A node that has been Unregistered but whose pool slot has not been recycled yet
			// must appear invalid: IsValid() includes !bPendingRemove, so dependency-resolution
			// and edge-edit paths can reject or skip logically-removed nodes instead of wiring
			// edges against a slot that is about to be reused.
			It("PendingRemoveNodeAppearsInvalid", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS

				FUpdateConnector A = ExecutionManager->RegisterSyncNode(FName(TEXT("A")), false, FUpdateDependencies{});
				FUpdateNodeBase* Node = FExecutionTestUtils::GetNodeFromConnector(A);
				ENTITY_TEST_NOT_NULL(TEXT("Registered node must have a valid backing node"), Node);
				if (!Node)
				{
					return;
				}

				ExecutionManager->Unregister(A);
				// The node is now logically removed; its pool slot (Type/Index) stays live until
				// the removal is fully processed at the next Execute.
				ENTITY_TEST_EQUAL(TEXT("Pending-remove node should appear invalid via IsValid()"), Node->IsValid(), false);

				// Drain the deferred removal and recycle the slot: the node must never read as
				// valid across the whole path. Reading the released slot is safe; the pool
				// keeps its memory allocated.
				ExecutionManager->Execute();
				ENTITY_TEST_EQUAL(TEXT("Released node slot should remain invalid after the drain"), Node->IsValid(), false);
			});
		});

		Describe("StandaloneSignalableNodes", [this]()
		{
			// A signalable node with no dependencies and no dependents must form its own
			// signalable graph (not join Root's non-signalable one), so IsSignaled() reflects
			// Signal() after the graph is built.
			It("DependencyFreeSignalableNodeIsSignaledAfterBuild", [this]()
			{
				EXECUTION_MANAGER_TEST_HARNESS

				FUpdateConnector Event = ExecutionManager->RegisterSyncNode(FName(TEXT("Event")), true, FUpdateDependencies{});
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Unsignaled event should not read as signaled"), ExecutionManager->IsSignaled(Event), false);

				ExecutionManager->Signal(Event);
				ENTITY_TEST_EQUAL(TEXT("Event should read as signaled after Signal"), ExecutionManager->IsSignaled(Event), true);

				ExecutionManager->Unregister(Event);
			});
		});

		Describe("RemovalChurn", [this]()
		{
			// A graph that is already dirty when the frame-end flush runs takes the flush's
			// dirty branch: members are compacted out while SubGraphIndex/SignaledNode stay
			// stale until the next Execute's rebuild. A second removal wave against that graph
			// must always be preceded by the rebuild; this pins that ordering.
			It("DirtyGraphRemovalChurnAcrossFlushes", [this]()
			{
				IConsoleVariable* ValidateCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityFrameWork.Execution.ValidateOnRegistration"));
				ENTITY_TEST_NOT_NULL(TEXT("ValidateOnRegistration cvar must exist"), ValidateCVar);
				if (!ValidateCVar)
				{
					return;
				}
				const int32 SavedValidate = ValidateCVar->GetInt();
				ValidateCVar->Set(1);
				ON_SCOPE_EXIT{ ValidateCVar->Set(SavedValidate); };

				EXECUTION_MANAGER_TEST_HARNESS

				// Chain A -> B -> C in one graph.
				FUpdateDependencies Deps;
				FUpdateConnector A = ExecutionManager->RegisterSyncNode(FName(TEXT("A")), false, FUpdateDependencies{});
				Deps.RunAfter.Add(A);
				FUpdateConnector B = ExecutionManager->RegisterSyncNode(FName(TEXT("B")), false, Deps);
				Deps.Clear();
				Deps.RunAfter.Add(B);
				FUpdateConnector C = ExecutionManager->RegisterSyncNode(FName(TEXT("C")), false, Deps);
				ExecutionManager->Execute();

				// Queue a removal, then dirty the same graph with a contradictory insert
				// (RunAfter C + RunBefore A forces Strategy E): the frame-end flush now takes
				// the dirty branch and compacts B out with the rebuild still pending.
				ExecutionManager->Unregister(B);
				Deps.Clear();
				Deps.RunAfter.Add(C);
				Deps.RunBefore.Add(A);
				FUpdateConnector Contradiction = ExecutionManager->RegisterSyncNode(FName(TEXT("Contradiction")), false, Deps);
				ExecutionManager->Execute();

				// Second wave against the graph that was stale-indexed at the end of the
				// previous frame.
				ExecutionManager->Unregister(C);
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Survivor should still be connected"), A.IsConnected(), true);

				ExecutionManager->Unregister(Contradiction);
				ExecutionManager->Unregister(A);
				ExecutionManager->Execute();
			});
		});

		Describe("IncrementalInserts", [this]()
		{
			It("MidFrameRegistrationDefersToNextExecute", [this]()
			{
				// bIncrementalInsert is set from the cvar at manager construction, so set it before the harness.
				IConsoleVariable* IncrementalInsertsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityFrameWork.Execution.IncrementalNodeInserts"));
				ENTITY_TEST_NOT_NULL(TEXT("IncrementalNodeInserts cvar must exist"), IncrementalInsertsCVar);
				if (!IncrementalInsertsCVar)
				{
					return;
				}
				const int32 SavedIncrementalInserts = IncrementalInsertsCVar->GetInt();
				IncrementalInsertsCVar->Set(1);
				ON_SCOPE_EXIT{ IncrementalInsertsCVar->Set(SavedIncrementalInserts); };

				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int ExecutionOrder = 1;
				int Func1Order = 0;
				int Func2Order = 0;

				FUpdateConnector Connector1 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func1Order = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Continuation = ExecutionManager->RegisterContinuation(FName("Continuation"), Deps);

				// 1 -> C
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to be executed 1st"), Func1Order, 1);

				// Register while the graph is suspended on the continuation. The graph shape must only
				// change at the next Execute, so the new node cannot run during the Continue() below even
				// though its RunAfter dep sits in the suspended graph (an inline window-insert would have
				// placed it after the continuation, right in the path of the resume).
				Deps.Clear();
				Deps.RunAfter.Add(Connector1);
				FUpdateConnector Connector2 = ExecutionManager->RegisterFunction([&](float DT)
				{
					Func2Order = ExecutionOrder++;
				}, Deps);

				ExecutionManager->Continue(Continuation);

				ENTITY_TEST_EQUAL(TEXT("Function registered mid-frame must not run during Continue"), Func2Order, 0);

				// Next frame: the deferred insert lands after the continuation, so the node runs when
				// the graph resumes.
				ExecutionManager->Execute();
				ExecutionManager->Continue(Continuation);

				ENTITY_TEST_EQUAL(TEXT("Expecting function1 to run again on the next frame"), Func1Order, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting the mid-frame registration to run on the next frame"), Func2Order, 3);

				ExecutionManager->Unregister(Connector1);
				ExecutionManager->Unregister(Connector2);
				ExecutionManager->Unregister(Continuation);
			});

			It("EdgeToPendingNodeDuringWindowInsert", [this]()
			{
				// Registration wires edges from placed nodes to nodes whose structural insert is
				// still pending. A window insert (Strategy B) into the placed graph in the same
				// drain walks those RunAfter edges; the pending node belongs to no subgraph yet,
				// so the insert bookkeeping must skip it.
				IConsoleVariable* IncrementalInsertsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityFrameWork.Execution.IncrementalNodeInserts"));
				ENTITY_TEST_NOT_NULL(TEXT("IncrementalNodeInserts cvar must exist"), IncrementalInsertsCVar);
				if (!IncrementalInsertsCVar)
				{
					return;
				}
				const int32 SavedIncrementalInserts = IncrementalInsertsCVar->GetInt();
				IncrementalInsertsCVar->Set(1);
				ON_SCOPE_EXIT{ IncrementalInsertsCVar->Set(SavedIncrementalInserts); };

				EXECUTION_MANAGER_TEST_HARNESS
				FUpdateDependencies Deps;
				int ExecutionOrder = 1;
				int AOrder = 0;
				int YOrder = 0;
				int XOrder = 0;
				int EndOrder = 0;

				FUpdateConnector AC = ExecutionManager->RegisterFunction([&](float DT)
				{
					AOrder = ExecutionOrder++;
				}, Deps);

				Deps.Clear();
				Deps.RunAfter.Add(AC);
				FUpdateConnector EndC = ExecutionManager->RegisterFunction([&](float DT)
				{
					EndOrder = ExecutionOrder++;
				}, Deps);

				// A -> End placed in a clean subgraph.
				ExecutionManager->Execute();

				// Y window-inserts between A and End at the next drain.
				Deps.Clear();
				Deps.RunAfter.Add(AC);
				Deps.RunBefore.Add(EndC);
				FUpdateConnector YC = ExecutionManager->RegisterFunction([&](float DT)
				{
					YOrder = ExecutionOrder++;
				}, Deps);

				// X is registered after Y: its registration wires End->RunAfter += X while X's own
				// insert is still pending, so Y's window insert walks End's RunAfter with X unplaced.
				Deps.Clear();
				Deps.RunBefore.Add(EndC);
				FUpdateConnector XC = ExecutionManager->RegisterFunction([&](float DT)
				{
					XOrder = ExecutionOrder++;
				}, Deps);

				ExecutionOrder = 1;
				AOrder = YOrder = XOrder = EndOrder = 0;
				ExecutionManager->Execute();

				ENTITY_TEST_EQUAL(TEXT("Expecting A to run first"), AOrder, 1);
				ENTITY_TEST_NOT_EQUAL(TEXT("Expecting Y to run"), YOrder, 0);
				ENTITY_TEST_NOT_EQUAL(TEXT("Expecting X to run"), XOrder, 0);
				ENTITY_TEST_EQUAL(TEXT("Expecting End to run last"), EndOrder, 4);

				ExecutionManager->Unregister(AC);
				ExecutionManager->Unregister(YC);
				ExecutionManager->Unregister(XC);
				ExecutionManager->Unregister(EndC);
			});
		});

		//@todo-ec : Tests to write
		// Multi object execution
		// Multi object
		// ObjectUpdate merging
		// ObjectUpdate unmerging
		// Unregistration + registration
		// Cycles handling
	}

} // FExecutionManagerTest

#undef LOCTEXT_NAMESPACE
