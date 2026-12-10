// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "EditorWorldUtils.h"
#include "Engine/World.h"
#include "GameplayTagContainer.h"
#include "InstancedActorsData.h"
#include "InstancedActorsEditorScriptingLibrary.h"
#include "InstancedActorsEditorSubsystem.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsScriptingTestTypes.h"
#include "InstancedActorsSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

namespace UE::InstancedActorsTestSuite::HandleReads
{
	// Runs Func with a script frame so RaiseScriptError reaches the capture; the empty string means nothing was raised.
	FString CaptureRaise(TFunctionRef<void()> Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Func]()
		{
			Func();
		});
		return Capture.GetCapturedMessage();
	}

	// An editor world initialized the way the level editor's is, with its own subsystems; never saved, so its map asset is not protected.
	struct FEditorWorldFixture
	{
		FEditorWorldFixture()
		{
			// every editor world in the process needs its own name: UEntityStreamingSubsystem keys its editor instances by world name
			const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsHandleReadsTestWorld"));
			const UWorld::InitializationValues InitializationValues;
			UWorld* NewWorld = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/false, WorldName, /*Package*/nullptr
				, /*bAddToRoot*/false, /*InShaderPlatform (default)*/SP_NumPlatforms, &InitializationValues, /*bInSkipInitWorld*/true);
			Scope = MakeUnique<FScopedEditorWorld>(NewWorld, InitializationValues);
		}

		UWorld& World() const
		{
			return *Scope->GetWorld();
		}

		TUniquePtr<FScopedEditorWorld> Scope;
	};

	// A game world with one hand-filled manager holding two instances, before BeginPlay.
	struct FGameWorldFixture
	{
		FGameWorldFixture()
		{
			if (!Wrapper.CreateTestWorld(EWorldType::Game) || Wrapper.GetTestWorld() == nullptr)
			{
				return;
			}
			Manager = Wrapper.GetTestWorld()->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (Manager == nullptr)
			{
				return;
			}
			InstanceData = &Manager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass(), FInstancedActorsTagSet()
				, /*bCreateEditorPreviewISMCs*/false);
			InstanceData->AddInstance(FTransform::Identity, /*bWorldSpace*/true);
			InstanceData->AddInstance(FTransform(FVector(100.0, 0.0, 0.0)), /*bWorldSpace*/true);
		}

		// False when the world, the manager or the instances could not be made; a test asserts this before using them.
		bool IsReady() const
		{
			return InstanceData != nullptr && InstanceData->GetNumInstances() == 2;
		}

		~FGameWorldFixture()
		{
			Wrapper.DestroyTestWorld(/*bForceGarbageCollect*/false);
		}

		FTestWorldWrapper Wrapper;
		AInstancedActorsManager* Manager = nullptr;
		UInstancedActorsData* InstanceData = nullptr;
	};
}

BEGIN_DEFINE_SPEC(FInstancedActorsHandleReadsSpec, "System.Mass.Scripting.InstancedActors.HandleReads"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<UE::InstancedActorsTestSuite::HandleReads::FEditorWorldFixture> Editor;
	TUniquePtr<FTestConsoleVariable> SettingsPresence;

	// The scripted add at Location into the fixture's level; an invalid handle after a failed test assert.
	FInstancedActorsInstanceHandle ScriptedAdd(const FVector& Location)
	{
		FInstancedActorsInstanceHandle Handle;
		const FString Raise = UE::InstancedActorsTestSuite::HandleReads::CaptureRaise([this, &Handle, &Location]()
		{
			Handle = UInstancedActorsEditorScriptingLibrary::InstanceActor(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FTransform(Location), Editor->World().PersistentLevel, FGameplayTagContainer(), AInstancedActorsManager::StaticClass());
		});
		TestTrue(TEXT("Scripted add: no raise"), Raise.IsEmpty());
		TestTrue(TEXT("Scripted add: live handle"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
		return Handle;
	}

	FInstancedActorsInstanceHandle ScriptedHandleByIndex(UInstancedActorsData* InstanceData, int32 Index, FString& OutRaise)
	{
		FInstancedActorsInstanceHandle Handle;
		OutRaise = UE::InstancedActorsTestSuite::HandleReads::CaptureRaise([&Handle, InstanceData, Index]()
		{
			Handle = UInstancedActorsEditorScriptingLibrary::GetInstanceHandleByIndex(InstanceData, Index);
		});
		return Handle;
	}

	FInstancedActorsInstanceInfo ScriptedInfo(const FInstancedActorsInstanceHandle& Handle, FString& OutRaise)
	{
		FInstancedActorsInstanceInfo Info;
		OutRaise = UE::InstancedActorsTestSuite::HandleReads::CaptureRaise([&Info, &Handle]()
		{
			Info = UInstancedActorsEditorScriptingLibrary::GetInstanceInfo(Handle);
		});
		return Info;
	}

	bool ScriptedHasSettings(TSubclassOf<AActor> ActorClass, bool bIncludeSuperClasses, FString& OutRaise)
	{
		bool bResult = true;
		OutRaise = UE::InstancedActorsTestSuite::HandleReads::CaptureRaise([&bResult, ActorClass, bIncludeSuperClasses]()
		{
			bResult = UInstancedActorsEditorScriptingLibrary::DoesActorClassHaveRegisteredSettings(ActorClass, bIncludeSuperClasses);
		});
		return bResult;
	}

	void TestEquality(const TCHAR* What, const FInstancedActorsInstanceHandle& A, const FInstancedActorsInstanceHandle& B, bool bExpected)
	{
		TestTrue(FString::Printf(TEXT("%s: =="), What), UInstancedActorsEditorScriptingLibrary::EqualEqual_InstanceHandle(A, B) == bExpected);
		TestTrue(FString::Printf(TEXT("%s: !="), What), UInstancedActorsEditorScriptingLibrary::NotEqual_InstanceHandle(A, B) != bExpected);
	}
END_DEFINE_SPEC(FInstancedActorsHandleReadsSpec)

void FInstancedActorsHandleReadsSpec::Define()
{
	using namespace UE::InstancedActorsTestSuite::HandleReads;

	BeforeEach([this]()
	{
		// no class settings are registered for the test actors
		SettingsPresence = MakeUnique<FTestConsoleVariable>(TEXT("IA.EditorEnforceActorClassSettingsPresence"));
		SettingsPresence->Set(TEXT("0"));
		Editor = MakeUnique<FEditorWorldFixture>();
		TestNotNull(TEXT("Editor world has the Instanced Actors subsystem"), Editor->World().GetSubsystem<UInstancedActorsSubsystem>());
	});

	AfterEach([this]()
	{
		Editor.Reset();
		SettingsPresence.Reset();
	});

	Describe(TEXT("GetInstanceHandleByIndex"), [this]()
	{
		It(TEXT("returns the handle the add returned, per index"), [this]()
		{
			const FInstancedActorsInstanceHandle First = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(FVector(200.0, 0.0, 0.0));
			if (!TestTrue(TEXT("Same data object"), First.IsValid() && First.GetInstanceActorData() == Second.GetInstanceActorData()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle ByIndex0 = ScriptedHandleByIndex(First.GetInstanceActorData(), First.GetIndex(), Raise);
			TestTrue(TEXT("First: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("First: the added handle"), ByIndex0 == First);
			const FInstancedActorsInstanceHandle ByIndex1 = ScriptedHandleByIndex(First.GetInstanceActorData(), Second.GetIndex(), Raise);
			TestTrue(TEXT("Second: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Second: the added handle"), ByIndex1 == Second);
		});

		It(TEXT("raises for data objects no manager holds, and for a destroyed manager"), [this]()
		{
			FString Raise;
			FInstancedActorsInstanceHandle Handle = ScriptedHandleByIndex(nullptr, 0, Raise);
			TestTrue(TEXT("None: raise"), Raise.Contains(TEXT("InstanceData is None")));
			TestFalse(TEXT("None: no handle"), Handle.IsValid());

			Handle = ScriptedHandleByIndex(GetMutableDefault<UInstancedActorsData>(), 0, Raise);
			TestTrue(TEXT("Class default object: raise"), Raise.Contains(TEXT("is not owned by an Instanced Actors manager")));
			TestFalse(TEXT("Class default object: no handle"), Handle.IsValid());

			UInstancedActorsData* Transient = NewObject<UInstancedActorsData>(GetTransientPackage());
			Handle = ScriptedHandleByIndex(Transient, 0, Raise);
			TestTrue(TEXT("Transient data object: raise"), Raise.Contains(TEXT("is not owned by an Instanced Actors manager")));
			TestFalse(TEXT("Transient data object: no handle"), Handle.IsValid());

			const FInstancedActorsInstanceHandle Added = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			AInstancedActorsManager* Manager = Added.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			UInstancedActorsData* Unheld = NewObject<UInstancedActorsData>(Manager);
			Handle = ScriptedHandleByIndex(Unheld, 0, Raise);
			TestTrue(TEXT("Data object the manager does not hold: raise"), Raise.Contains(TEXT("is not a data object of")));
			TestFalse(TEXT("Data object the manager does not hold: no handle"), Handle.IsValid());

			UInstancedActorsData* InstanceData = Added.GetInstanceActorData();
			Editor->World().DestroyActor(Manager);
			Handle = ScriptedHandleByIndex(InstanceData, 0, Raise);
			TestTrue(TEXT("Destroyed manager: raise"), Raise.Contains(TEXT("is destroyed or no longer in a world")));
			TestFalse(TEXT("Destroyed manager: no handle"), Handle.IsValid());
		});

		It(TEXT("raises for an index out of range, naming the range"), [this]()
		{
			const FInstancedActorsInstanceHandle Added = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			UInstancedActorsData* InstanceData = Added.GetInstanceActorData();
			if (!TestNotNull(TEXT("Data object"), InstanceData))
			{
				return;
			}
			const int32 NumInstances = InstanceData->GetNumInstances();
			FString Raise;
			FInstancedActorsInstanceHandle Handle = ScriptedHandleByIndex(InstanceData, -1, Raise);
			TestTrue(TEXT("-1: raise"), Raise.Contains(TEXT("Index -1 is out of range")));
			TestTrue(TEXT("-1: names the range"), Raise.Contains(FString::Printf(TEXT("has instances 0 to %d"), NumInstances - 1)));
			TestFalse(TEXT("-1: no handle"), Handle.IsValid());
			Handle = ScriptedHandleByIndex(InstanceData, NumInstances, Raise);
			TestTrue(TEXT("Count: raise"), Raise.Contains(FString::Printf(TEXT("Index %d is out of range"), NumInstances)));
			TestFalse(TEXT("Count: no handle"), Handle.IsValid());
		});

		It(TEXT("returns a removed slot's handle, which is not live"), [this]()
		{
			const FInstancedActorsInstanceHandle Kept = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			const FInstancedActorsInstanceHandle Removed = ScriptedAdd(FVector(200.0, 0.0, 0.0));
			UInstancedActorsData* InstanceData = Removed.GetInstanceActorData();
			if (!TestNotNull(TEXT("Data object"), InstanceData) || !TestTrue(TEXT("Removed"), InstanceData->RemoveInstance(Removed)))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedHandleByIndex(InstanceData, Removed.GetIndex(), Raise);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("The removed slot's handle"), Handle == Removed);
			TestFalse(TEXT("Not live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestTrue(TEXT("The kept instance stays live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Kept));
		});

		It(TEXT("counts spawned entities once the manager spawned them, and raises for a data object with no instances"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world ready"), Game.IsReady()))
			{
				return;
			}
			UInstancedActorsData& InstanceData = *Game.InstanceData;
			// the spawned state SpawnEntities leaves, built by hand: the transforms consumed, one live entity and one removed slot
			InstanceData.InstanceTransforms.Reset();
			InstanceData.Entities.SetNum(2);
			InstanceData.Entities[0] = FMassEntityHandle(/*InIndex*/1, /*InSerialNumber*/1);
			FString Raise;
			const FInstancedActorsInstanceHandle Live = ScriptedHandleByIndex(&InstanceData, 0, Raise);
			TestTrue(TEXT("Spawned, index 0: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Spawned, index 0: live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Live));
			const FInstancedActorsInstanceHandle Removed = ScriptedHandleByIndex(&InstanceData, 1, Raise);
			TestTrue(TEXT("Spawned, index 1: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Spawned, index 1: a handle"), Removed.IsValid());
			TestFalse(TEXT("Spawned, index 1: not live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Removed));
			ScriptedHandleByIndex(&InstanceData, 2, Raise);
			TestTrue(TEXT("Spawned, index 2: raise"), Raise.Contains(TEXT("has instances 0 to 1")));

			// nothing later in the fixture may see the fake entities
			InstanceData.Entities.Reset();
			const FInstancedActorsInstanceHandle Empty = ScriptedHandleByIndex(&InstanceData, 0, Raise);
			TestTrue(TEXT("No instances: raise"), Raise.Contains(TEXT("has no instances")));
			TestFalse(TEXT("No instances: no handle"), Empty.IsValid());
		});
	});

	Describe(TEXT("IsLiveInstance"), [this]()
	{
		It(TEXT("is false for a manager in no world"), [this]()
		{
			// an actor made outside a level answers GetWorld() with null, the state FindDeadManagerRefusal refuses
			AInstancedActorsManager* Manager = NewObject<AInstancedActorsManager>(GetTransientPackage());
			if (!TestNull(TEXT("In no world"), Manager->GetWorld()))
			{
				return;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			InstanceData.InstanceTransforms.Add(FTransform::Identity);
			const FInstancedActorsInstanceHandle Handle(InstanceData, FInstancedActorsInstanceIndex(0));
			TestTrue(TEXT("The slot holds an instance"), InstanceData.IsValidInstance(Handle));
			TestFalse(TEXT("Not live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
		});
	});

	Describe(TEXT("Get Instance Handle (by Index) Blueprint node"), [this]()
	{
		It(TEXT("returns handles by the spawned entities once the manager spawned them"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world ready"), Game.IsReady()))
			{
				return;
			}
			UInstancedActorsData& InstanceData = *Game.InstanceData;
			// the spawned state SpawnEntities leaves, built by hand: the transforms consumed, one live entity and one removed slot
			InstanceData.InstanceTransforms.Reset();
			InstanceData.Entities.SetNum(2);
			InstanceData.Entities[0] = FMassEntityHandle(/*InIndex*/1, /*InSerialNumber*/1);
			const FInstancedActorsInstanceHandle Live = UInstancedActorsEditorSubsystem::GetInstanceHandle(&InstanceData, 0);
			TestTrue(TEXT("Index 0: the slot's handle"), Live == FInstancedActorsInstanceHandle(InstanceData, FInstancedActorsInstanceIndex(0)));
			TestTrue(TEXT("Index 0: live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Live));
			const FInstancedActorsInstanceHandle Removed = UInstancedActorsEditorSubsystem::GetInstanceHandle(&InstanceData, 1);
			TestTrue(TEXT("Index 1: the slot's handle"), Removed == FInstancedActorsInstanceHandle(InstanceData, FInstancedActorsInstanceIndex(1)));
			AddExpectedMessage(TEXT("Invalid data, returning default handle."), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
			TestFalse(TEXT("Index 2: no handle"), UInstancedActorsEditorSubsystem::GetInstanceHandle(&InstanceData, 2).IsValid());

			// nothing later in the fixture may see the fake entities
			InstanceData.Entities.Reset();
		});
	});

	Describe(TEXT("GetInstanceInfo and handle equality"), [this]()
	{
		It(TEXT("reports the manager, data object, class and index, for a removed slot too"), [this]()
		{
			const FInstancedActorsInstanceHandle First = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(FVector(200.0, 0.0, 0.0));
			UInstancedActorsData* InstanceData = Second.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), First.GetManager()) || !TestNotNull(TEXT("Data object"), InstanceData))
			{
				return;
			}
			FString Raise;
			FInstancedActorsInstanceInfo Info = ScriptedInfo(First, Raise);
			TestTrue(TEXT("First: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("First: manager"), Info.Manager.Get() == First.GetManager());
			TestTrue(TEXT("First: data object"), Info.InstanceData.Get() == First.GetInstanceActorData());
			TestTrue(TEXT("First: actor class"), Info.ActorClass == AInstancedActorsScriptingTestMeshActor::StaticClass());
			TestEqual(TEXT("First: index"), Info.Index, 0);
			Info = ScriptedInfo(Second, Raise);
			TestTrue(TEXT("Second: no raise"), Raise.IsEmpty());
			TestEqual(TEXT("Second: index"), Info.Index, 1);

			if (!TestTrue(TEXT("Removed"), InstanceData->RemoveInstance(Second)))
			{
				return;
			}
			Info = ScriptedInfo(Second, Raise);
			TestTrue(TEXT("Removed slot: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Removed slot: manager"), Info.Manager.Get() == Second.GetManager());
			TestTrue(TEXT("Removed slot: data object"), Info.InstanceData.Get() == Second.GetInstanceActorData());
			TestTrue(TEXT("Removed slot: actor class"), Info.ActorClass == AInstancedActorsScriptingTestMeshActor::StaticClass());
			TestEqual(TEXT("Removed slot: index"), Info.Index, 1);
		});

		It(TEXT("raises for a default handle, a data object no manager owns, and a destroyed manager"), [this]()
		{
			FString Raise;
			FInstancedActorsInstanceInfo Info = ScriptedInfo(FInstancedActorsInstanceHandle(), Raise);
			TestTrue(TEXT("Default handle: raise"), Raise.Contains(TEXT("names no data object")));
			TestNull(TEXT("Default handle: no manager"), Info.Manager.Get());

			UInstancedActorsData* Transient = NewObject<UInstancedActorsData>(GetTransientPackage());
			Info = ScriptedInfo(FInstancedActorsInstanceHandle(*Transient, FInstancedActorsInstanceIndex(0)), Raise);
			TestTrue(TEXT("Transient data object: raise"), Raise.Contains(TEXT("is not owned by an Instanced Actors manager")));
			TestNull(TEXT("Transient data object: no data object"), Info.InstanceData.Get());

			const FInstancedActorsInstanceHandle Added = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			AInstancedActorsManager* Manager = Added.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			UInstancedActorsData* Unheld = NewObject<UInstancedActorsData>(Manager);
			Info = ScriptedInfo(FInstancedActorsInstanceHandle(*Unheld, FInstancedActorsInstanceIndex(0)), Raise);
			TestTrue(TEXT("Data object the manager does not hold: raise"), Raise.Contains(TEXT("is not a data object of")));
			TestNull(TEXT("Data object the manager does not hold: no manager"), Info.Manager.Get());

			Editor->World().DestroyActor(Manager);
			Info = ScriptedInfo(Added, Raise);
			TestTrue(TEXT("Destroyed manager: raise"), Raise.Contains(TEXT("is destroyed or no longer in a world")));
			TestNull(TEXT("Destroyed manager: no manager"), Info.Manager.Get());
		});

		It(TEXT("compares handles by data object and index"), [this]()
		{
			const FInstancedActorsInstanceHandle First = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(FVector(200.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Data object"), First.GetInstanceActorData()))
			{
				return;
			}
			const FInstancedActorsInstanceHandle Copy = First;
			TestEquality(TEXT("A copy"), First, Copy, /*bExpected*/true);
			FString Raise;
			TestEquality(TEXT("The handle by index"), First, ScriptedHandleByIndex(First.GetInstanceActorData(), First.GetIndex(), Raise)
				, /*bExpected*/true);
			TestEquality(TEXT("Two default handles"), FInstancedActorsInstanceHandle(), FInstancedActorsInstanceHandle(), /*bExpected*/true);
			TestEquality(TEXT("Another index"), First, Second, /*bExpected*/false);
			UInstancedActorsData* Other = NewObject<UInstancedActorsData>(GetTransientPackage());
			TestEquality(TEXT("Another data object"), First, FInstancedActorsInstanceHandle(*Other, First.GetInstanceIndex()), /*bExpected*/false);
			TestEquality(TEXT("A default handle"), First, FInstancedActorsInstanceHandle(), /*bExpected*/false);
		});

		It(TEXT("reads the selected instances back as their manager, class and indices"), [this]()
		{
			const FInstancedActorsInstanceHandle First = ScriptedAdd(FVector(100.0, 0.0, 0.0));
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(FVector(200.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Manager"), First.GetManager()))
			{
				return;
			}
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			FString Raise = CaptureRaise([&First, &Second]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ First, Second }, /*bAppend*/false);
			});
			TestTrue(TEXT("Select: no raise"), Raise.IsEmpty());
			const TArray<FInstancedActorsInstanceHandle> Selected = UInstancedActorsEditorScriptingLibrary::GetSelectedInstances();
			if (TestEqual(TEXT("Two instances selected"), Selected.Num(), 2))
			{
				for (int32 SelectedIndex = 0; SelectedIndex < Selected.Num(); ++SelectedIndex)
				{
					const FInstancedActorsInstanceInfo Info = ScriptedInfo(Selected[SelectedIndex], Raise);
					TestTrue(TEXT("Info: no raise"), Raise.IsEmpty());
					TestTrue(TEXT("Info: the selected manager"), Info.Manager.Get() == First.GetManager());
					TestTrue(TEXT("Info: the class"), Info.ActorClass == AInstancedActorsScriptingTestMeshActor::StaticClass());
					TestEqual(TEXT("Info: the index, in selection order"), Info.Index, SelectedIndex == 0 ? First.GetIndex() : Second.GetIndex());
				}
			}
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
		});
	});

	Describe(TEXT("DoesActorClassHaveRegisteredSettings"), [this]()
	{
		It(TEXT("answers False for a class without settings, with and without super classes"), [this]()
		{
			// with super classes the lookup also asks for Actor and Object by name; a project registry row of either name turns that half True
			const UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!TestTrue(TEXT("The editor world has the Instanced Actors subsystem")
				, EditorWorld != nullptr && EditorWorld->GetSubsystem<UInstancedActorsSubsystem>() != nullptr))
			{
				return;
			}
			FString Raise;
			TestFalse(TEXT("With super classes")
				, ScriptedHasSettings(AInstancedActorsScriptingTestMeshActor::StaticClass(), /*bIncludeSuperClasses*/true, Raise));
			TestTrue(TEXT("With super classes: no raise"), Raise.IsEmpty());
			TestFalse(TEXT("Without super classes")
				, ScriptedHasSettings(AInstancedActorsScriptingTestMeshActor::StaticClass(), /*bIncludeSuperClasses*/false, Raise));
			TestTrue(TEXT("Without super classes: no raise"), Raise.IsEmpty());
		});

		It(TEXT("raises for a None class"), [this]()
		{
			FString Raise;
			TestFalse(TEXT("False"), ScriptedHasSettings(nullptr, /*bIncludeSuperClasses*/true, Raise));
			TestTrue(TEXT("Raise"), Raise.Contains(TEXT("ActorClass is None")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
