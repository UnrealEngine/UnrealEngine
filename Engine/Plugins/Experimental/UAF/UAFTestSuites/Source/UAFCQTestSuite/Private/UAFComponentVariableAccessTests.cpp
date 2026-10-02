// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "CQTest.h"
#include "Editor.h"
#include "Animation/AnimSequence.h"
#include "AnimNextTest.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "UncookedOnlyUtils.h"
#include "BindingPropertyUtils.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Module/AnimNextModuleFactory.h"
#include "Module/ModuleTaskContext.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/SystemReference.h"
#include "Module/UAFSystemAssetData.h"
#include "Module/UAFWeakSystemReference.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "Variables/UAFInputVariableContext.h"
#include "ObjectTools.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMHost.h"
#include "StructUtils/InstancedStruct.h"
#include "UAFTestBlueprintLibrary.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/AnimNextSharedVariablesFactory.h"
#include "Variables/AnimNextUniversalObjectLocatorBindingData.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFInputVariableReference.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Tests
{

// Verifies the external UUAFComponent variable API against a live system: the boundary
// only reaches Input-scope variables. Internal and Local (private) variables must be
// unreachable from outside UAF even though they exist on the same provider asset.
TEST_CLASS(FUAFComponentVariableAccessTests, "Animation.UAF.System")
{
	UUAFSharedVariables* SharedVariables = nullptr;
	UUAFSharedVariables* MoveTargetAsset = nullptr;
	UUAFSystem* System = nullptr;
	AActor* Actor = nullptr;
	UUAFComponent* Component = nullptr;
	UEditorActorSubsystem* EditorActorSubsystem = nullptr;

	static constexpr float InputDefault = 1.0f;

	BEFORE_EACH()
	{
		EditorActorSubsystem = GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
		ASSERT_THAT(IsNotNull(EditorActorSubsystem));
	}

	AFTER_EACH()
	{
		if (Component)
		{
			Component->UnregisterComponent();
			Component = nullptr;
		}
		if (Actor)
		{
			EditorActorSubsystem->DestroyActor(Actor);
			Actor = nullptr;
		}
		if (System)
		{
			ObjectTools::DeleteSingleObject(System);
			System = nullptr;
		}
		if (SharedVariables)
		{
			ObjectTools::DeleteSingleObject(SharedVariables);
			SharedVariables = nullptr;
		}
		EditorActorSubsystem = nullptr;
		FUtils::CleanupAfterTests();
	}

	// Authors a variable and forces it into the requested scope via the interface (the
	// concrete entry's setters are friend-gated).
	void AddScopedVariable(const FString& InName, const FString& InDefault, EUAFVariableScope InScope)
	{
		UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(SharedVariables, FAnimNextParamType::GetType<float>(), InName, InDefault);
		ASSERT_THAT(IsNotNull(Entry));
		IUAFRigVMVariableInterface* VariableInterface = Entry;
		ASSERT_THAT(IsTrue(VariableInterface->SetVariableScope(InScope)));
		ASSERT_THAT(AreEqual(InScope, VariableInterface->GetVariableScope()));
	}

	TEST_METHOD(ExternalApi_ReachesInputScopeOnly)
	{
		TestCommandBuilder
			.Do(TEXT("Author a provider with one variable per scope"), [&]()
			{
				UObject* SharedObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("NewSharedVariables"));
				SharedVariables = CastChecked<UUAFSharedVariables>(SharedObject);

				AddScopedVariable(TEXT("InputVar"), TEXT("1.0"), EUAFVariableScope::Input);
				AddScopedVariable(TEXT("InternalVar"), TEXT("2.0"), EUAFVariableScope::Internal);
				AddScopedVariable(TEXT("LocalVar"), TEXT("3.0"), EUAFVariableScope::Local);

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables));
				ASSERT_THAT(IsNotNull(ClientHost));
				ClientHost->RecompileVM();

				// The compile must place Input variables in the Input bag and the rest in the Internal bag
				ASSERT_THAT(IsTrue(SharedVariables->GetInputVariableDefaults().FindPropertyDescByName(TEXT("InputVar")) != nullptr));
				ASSERT_THAT(IsTrue(SharedVariables->GetInternalVariableDefaults().FindPropertyDescByName(TEXT("InternalVar")) != nullptr));
				ASSERT_THAT(IsTrue(SharedVariables->GetInternalVariableDefaults().FindPropertyDescByName(TEXT("LocalVar")) != nullptr));
				ASSERT_THAT(IsTrue(SharedVariables->GetInputVariableDefaults().FindPropertyDescByName(TEXT("InternalVar")) == nullptr));
			})
			.Then(TEXT("Create a system and run it on a spawned component"), [&]()
			{
				UObject* SystemObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("NewUAFSystem"));
				System = CastChecked<UUAFSystem>(SystemObject);

				Actor = EditorActorSubsystem->SpawnActorFromClass(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(Actor));

				Component = NewObject<UUAFComponent>(Actor);
				ASSERT_THAT(IsNotNull(Component));

				TInstancedStruct<FUAFSystemFactoryAsset> AssetData = TInstancedStruct<FUAFSystemFactoryAsset_System>::Make(System);
				Component->SetAsset(MoveTemp(AssetData));
				Actor->AddInstanceComponent(Component);
				Component->RegisterComponent();

				ASSERT_THAT(IsTrue(Component->GetSystemReference().IsValid()));
			})
			.Then(TEXT("Input variables round-trip through the external API"), [&]()
			{
				const FUAFInputVariableReference InputRef = FUAFInputVariableReference::FromName(TEXT("InputVar"), SharedVariables);

				// Read the compiled default back first
				float Value = 0.0f;
				ASSERT_THAT(IsTrue(Component->GetVariable(InputRef, Value)));
				ASSERT_THAT(IsTrue(Value == InputDefault));

				// Then write and read back the new value (visible without a flush)
				ASSERT_THAT(IsTrue(Component->SetVariable(InputRef, 42.0f)));
				Value = 0.0f;
				ASSERT_THAT(IsTrue(Component->GetVariable(InputRef, Value)));
				ASSERT_THAT(IsTrue(Value == 42.0f));
			})
			.Then(TEXT("Internal variables are not reachable from outside UAF"), [&]()
			{
				const FUAFInputVariableReference InternalRef = FUAFInputVariableReference::FromName(TEXT("InternalVar"), SharedVariables);

				float Value = 0.0f;
				ASSERT_THAT(IsFalse(Component->GetVariable(InternalRef, Value)));
				ASSERT_THAT(IsFalse(Component->SetVariable(InternalRef, 99.0f)));
			})
			.Then(TEXT("Local (private) variables are not reachable from outside UAF"), [&]()
			{
				const FUAFInputVariableReference LocalRef = FUAFInputVariableReference::FromName(TEXT("LocalVar"), SharedVariables);

				float Value = 0.0f;
				ASSERT_THAT(IsFalse(Component->GetVariable(LocalRef, Value)));
				ASSERT_THAT(IsFalse(Component->SetVariable(LocalRef, 99.0f)));
			});
	}

	// Flips a System-owned variable's scope by name and recompiles - mirrors the outliner path
	// (IUAFRigVMVariableInterface::SetVariableScope).
	void SetSystemVariableScope(const FName& InName, EUAFVariableScope InScope)
	{
		UUAFRigVMAssetEntry* Entry = UAFTestsUtilities::FindEntryByName(System, InName);
		ASSERT_THAT(IsNotNull(Entry));
		IUAFRigVMVariableInterface* VariableInterface = Cast<IUAFRigVMVariableInterface>(Entry);
		ASSERT_THAT(IsNotNull(VariableInterface));
		ASSERT_THAT(IsTrue(VariableInterface->SetVariableScope(InScope)));

		IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(System));
		ASSERT_THAT(IsNotNull(ClientHost));
		ClientHost->RecompileVM();
	}

	// Flipping a variable that a graph Get node reads to Input and back must recompile and
	// bind the VM without crashing. Reaching the end of the test without a crash is the
	// assertion; the name-checked bind then also fails loud rather than binding mismatched memory.
	TEST_METHOD(ScopeFlip_WithGetNode_RecompilesAndBindsWithoutCrash)
	{
		TestCommandBuilder
			.Do(TEXT("Create a system with a variable read by a graph Get node"), [&]()
			{
				UObject* SystemObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("NewUAFSystem"));
				System = CastChecked<UUAFSystem>(SystemObject);

				UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(System, FAnimNextParamType::GetType<float>(), TEXT("V"), TEXT("1.0"));
				ASSERT_THAT(IsNotNull(Entry));

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(System));
				ASSERT_THAT(IsNotNull(ClientHost));
				URigVMController* Controller = ClientHost->GetControllerByName(TEXT("RigVMGraph"));
				ASSERT_THAT(IsNotNull(Controller));
				URigVMGraph* Graph = Controller->GetGraph();
				ASSERT_THAT(IsNotNull(Graph));

				URigVMVariableNode* GetNode = UAFTestsUtilities::AddVariableGetterNode(System, Graph, TEXT("V"), TEXT("float"));
				ASSERT_THAT(IsNotNull(GetNode));

				ClientHost->RecompileVM();
			})
			.Then(TEXT("Flip the read variable Internal -> Input -> Internal -> Input (recompiles each time, no crash)"), [&]()
			{
				SetSystemVariableScope(TEXT("V"), EUAFVariableScope::Input);
				ASSERT_THAT(IsTrue(System->GetInputVariableDefaults().FindPropertyDescByName(TEXT("V")) != nullptr));

				SetSystemVariableScope(TEXT("V"), EUAFVariableScope::Internal);
				ASSERT_THAT(IsTrue(System->GetInternalVariableDefaults().FindPropertyDescByName(TEXT("V")) != nullptr));

				// Leave it Input for the bind check below.
				SetSystemVariableScope(TEXT("V"), EUAFVariableScope::Input);
			})
			.Then(TEXT("Binding the system on a component initializes (name-checked bind) without crashing"), [&]()
			{
				Actor = EditorActorSubsystem->SpawnActorFromClass(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(Actor));

				Component = NewObject<UUAFComponent>(Actor);
				ASSERT_THAT(IsNotNull(Component));

				TInstancedStruct<FUAFSystemFactoryAsset> AssetData = TInstancedStruct<FUAFSystemFactoryAsset_System>::Make(System);
				Component->SetAsset(MoveTemp(AssetData));
				Actor->AddInstanceComponent(Component);
				Component->RegisterComponent();

				ASSERT_THAT(IsTrue(Component->GetSystemReference().IsValid()));
			});
	}

	// Writing an Input variable from a graph Set node is forbidden. The compile must fail on
	// both channels: the results window and the asset's CompilationState. CompilationState
	// drives the compile-button status; an error that only reaches the log shows a green tick
	// over broken content.
	TEST_METHOD(SetNodeOnInputVariable_FailsCompileState)
	{
		TestCommandBuilder
			.Do(TEXT("Create a system with a graph Set node writing a variable"), [&]()
			{
				UObject* SystemObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("NewUAFSystem"));
				System = CastChecked<UUAFSystem>(SystemObject);

				UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(System, FAnimNextParamType::GetType<float>(), TEXT("V"), TEXT("1.0"));
				ASSERT_THAT(IsNotNull(Entry));

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(System));
				ASSERT_THAT(IsNotNull(ClientHost));
				URigVMController* Controller = ClientHost->GetControllerByName(TEXT("RigVMGraph"));
				ASSERT_THAT(IsNotNull(Controller));

				URigVMVariableNode* SetNode = Controller->AddVariableNode(TEXT("V"), TEXT("float"), /*InCPPTypeObject*/ nullptr, /*bIsGetter*/ false, FString(), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ true);
				ASSERT_THAT(IsNotNull(SetNode));
			})
			.Then(TEXT("Writing an Internal variable compiles clean (green tick)"), [&]()
			{
				SetSystemVariableScope(TEXT("V"), EUAFVariableScope::Internal);
				ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFTestBlueprintLibrary::GetCompilationState(System)));
			})
			.Then(TEXT("Flipping the written variable to Input makes the Set forbidden: compile fails"), [&]()
			{
				// Occurrences=0 means "expected at least once". A scope flip drives several recompiles, so
				// the exact count is not pinned.
				TestRunner->AddExpectedError(TEXT("which has Input scope"), EAutomationExpectedErrorFlags::Contains, 0);

				SetSystemVariableScope(TEXT("V"), EUAFVariableScope::Input);
				ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithErrors, UUAFTestBlueprintLibrary::GetCompilationState(System)));
			});
	}

	// Component input pose bindings queue module tasks that mutate an Input-scope
	// FUAFValueBundle in place. Both mutable-access and set paths must reach the Input
	// storage; a task that cannot update its bundle silently breaks every pose binding.
	TEST_METHOD(InputBinding_TaskCanWriteInputValueBundle)
	{
		TestCommandBuilder
			.Do(TEXT("Author a provider with an Input-scope value bundle variable"), [&]()
			{
				UObject* SharedObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_InputBundle"));
				SharedVariables = CastChecked<UUAFSharedVariables>(SharedObject);

				UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(SharedVariables, FAnimNextParamType::GetType<FUAFValueBundle>(), TEXT("Pose"), FString());
				ASSERT_THAT(IsNotNull(Entry));
				IUAFRigVMVariableInterface* VariableInterface = Entry;
				ASSERT_THAT(IsTrue(VariableInterface->SetVariableScope(EUAFVariableScope::Input)));

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables));
				ASSERT_THAT(IsNotNull(ClientHost));
				ClientHost->RecompileVM();
				ASSERT_THAT(IsTrue(SharedVariables->GetInputVariableDefaults().FindPropertyDescByName(TEXT("Pose")) != nullptr));
			})
			.Then(TEXT("A queued module task can mutate the Input bundle in place"), [&]()
			{
				UObject* SystemObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("Sys_InputBundle"));
				System = CastChecked<UUAFSystem>(SystemObject);

				UWorld* World = GEditor->GetEditorWorldContext().World();
				ASSERT_THAT(IsNotNull(World));

				FSystemReference SystemRef(FUAFSystemFactoryAsset_System(System), World, EAnimNextModuleInitMethod::None, FUAFInputVariableContext::Create());
				ASSERT_THAT(IsTrue(SystemRef.IsValid()));

				const FUAFInputVariableReference PoseRef = FUAFInputVariableReference::FromName(TEXT("Pose"), SharedVariables);

				// The same task shape the component's pose bindings queue; injection requests use the set
				// path. Both must reach Input storage from a module task.
				bool bTaskRan = false;
				bool bAccessSucceeded = false;
				bool bSetSucceeded = false;
				SystemRef.QueueTask([&bTaskRan, &bAccessSucceeded, &bSetSucceeded, PoseRef, &SystemRef](const FModuleTaskContext& InContext)
				{
					bTaskRan = true;

					FUAFValueBundle SetBundle;
					bSetSucceeded = InContext.SetVariable(FAnimNextVariableReference(PoseRef), SetBundle);

					bAccessSucceeded = InContext.AccessVariable<FUAFValueBundle>(FAnimNextVariableReference(PoseRef), [&SystemRef](FUAFValueBundle& InValueBundle)
					{
						InValueBundle.SetAsSystemOutput(FUAFWeakSystemReference(SystemRef));
					});
				});
				SystemRef.RunEvent(FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName, 0.1f);

				ASSERT_THAT(IsTrue(bTaskRan));
				ASSERT_THAT(IsTrue(bAccessSucceeded));
				ASSERT_THAT(IsTrue(bSetSucceeded));

				// The write must be observable through the external read path
				bool bIsRefPose = true;
				const EPropertyBagResult ReadResult = SystemRef.ReadVariable(PoseRef, FAnimNextParamType::GetType<FUAFValueBundle>(), [&bIsRefPose](TConstArrayView<uint8> InData)
				{
					FUAFValueBundle Bundle;
					FUAFValueBundle::StaticStruct()->CopyScriptStruct(&Bundle, InData.GetData());
					bIsRefPose = Bundle.IsRefPose();
				});
				ASSERT_THAT(AreEqual(EPropertyBagResult::Success, ReadResult));
				ASSERT_THAT(IsFalse(bIsRefPose));

				SystemRef.Reset();
			});
	}

	// Input-scope reads must convert between compatible types like container reads do
	// (choosers read float variables as double). Name-only references must resolve to Input
	// variables through the registered providers.
	TEST_METHOD(InputRead_ConvertsTypesAndResolvesNameOnly)
	{
		TestCommandBuilder
			.Do(TEXT("Author a referenced provider with an Input float variable"), [&]()
			{
				UObject* SharedObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_ConvertRead"));
				SharedVariables = CastChecked<UUAFSharedVariables>(SharedObject);
				AddScopedVariable(TEXT("F"), TEXT("1.5"), EUAFVariableScope::Input);

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables));
				ASSERT_THAT(IsNotNull(ClientHost));
				ClientHost->RecompileVM();

				UObject* SystemObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("Sys_ConvertRead"));
				System = CastChecked<UUAFSystem>(SystemObject);
				UUAFRigVMAssetEditorData* SystemEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(System);
				ASSERT_THAT(IsNotNull(SystemEditorData));
				ASSERT_THAT(IsNotNull(SystemEditorData->AddSharedVariables(SharedVariables)));
			})
			.Then(TEXT("External and in-module reads convert; name-only references resolve"), [&]()
			{
				UWorld* World = GEditor->GetEditorWorldContext().World();
				ASSERT_THAT(IsNotNull(World));

				FSystemReference SystemRef(FUAFSystemFactoryAsset_System(System), World, EAnimNextModuleInitMethod::None, FUAFInputVariableContext::Create());
				ASSERT_THAT(IsTrue(SystemRef.IsValid()));

				const FUAFInputVariableReference QualifiedRef = FUAFInputVariableReference::FromName(TEXT("F"), SharedVariables);

				// External converting read (float variable read as double)
				double ExternalValue = 0.0;
				const EPropertyBagResult ExternalResult = SystemRef.ReadVariable(QualifiedRef, FAnimNextParamType::GetType<double>(), [&ExternalValue](TConstArrayView<uint8> InData)
				{
					ExternalValue = *reinterpret_cast<const double*>(InData.GetData());
				});
				ASSERT_THAT(AreEqual(EPropertyBagResult::Success, ExternalResult));
				ASSERT_THAT(IsTrue(ExternalValue == 1.5));

				// In-module reads: converting typed read and legacy name-only resolution
				bool bConvertedRead = false;
				bool bNameOnlyRead = false;
				SystemRef.QueueTask([&bConvertedRead, &bNameOnlyRead, QualifiedRef](const FModuleTaskContext& InContext)
				{
					double ConvertedValue = 0.0;
					bConvertedRead = InContext.GetAssetInstance().GetVariable(FAnimNextVariableReference(QualifiedRef), ConvertedValue) == EPropertyBagResult::Success && ConvertedValue == 1.5;

					PRAGMA_DISABLE_DEPRECATION_WARNINGS
					const FAnimNextVariableReference NameOnlyRef(FName(TEXT("F")));
					PRAGMA_ENABLE_DEPRECATION_WARNINGS
					float NameOnlyValue = 0.0f;
					bNameOnlyRead = InContext.GetAssetInstance().GetVariable(NameOnlyRef, NameOnlyValue) == EPropertyBagResult::Success && NameOnlyValue == 1.5f;
				});
				SystemRef.RunEvent(FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName, 0.1f);

				ASSERT_THAT(IsTrue(bConvertedRead));
				ASSERT_THAT(IsTrue(bNameOnlyRead));

				SystemRef.Reset();
			});
	}

	// A loaded soft pointer written from outside lands in a hard object Input variable.
	TEST_METHOD(InputWrite_ConvertsSoftObjectToObject)
	{
		TestCommandBuilder
			.Do(TEXT("Author a provider with an Input anim sequence variable"), [&]()
			{
				SharedVariables = CastChecked<UUAFSharedVariables>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_SoftWrite")));
				UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(SharedVariables, FAnimNextParamType::GetType<TObjectPtr<UAnimSequence>>(), TEXT("Anim"), FString());
				ASSERT_THAT(IsNotNull(Entry));
				IUAFRigVMVariableInterface* VariableInterface = Entry;
				ASSERT_THAT(IsTrue(VariableInterface->SetVariableScope(EUAFVariableScope::Input)));

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables));
				ASSERT_THAT(IsNotNull(ClientHost));
				ClientHost->RecompileVM();

				System = CastChecked<UUAFSystem>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("Sys_SoftWrite")));
				UUAFRigVMAssetEditorData* SystemEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(System);
				ASSERT_THAT(IsNotNull(SystemEditorData));
				ASSERT_THAT(IsNotNull(SystemEditorData->AddSharedVariables(SharedVariables)));
			})
			.Then(TEXT("Spawn a component running the system"), [&]()
			{
				Actor = EditorActorSubsystem->SpawnActorFromClass(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(Actor));

				Component = NewObject<UUAFComponent>(Actor);
				ASSERT_THAT(IsNotNull(Component));

				TInstancedStruct<FUAFSystemFactoryAsset> AssetData = TInstancedStruct<FUAFSystemFactoryAsset_System>::Make(System);
				Component->SetAsset(MoveTemp(AssetData));
				Actor->AddInstanceComponent(Component);
				Component->RegisterComponent();

				ASSERT_THAT(IsTrue(Component->GetSystemReference().IsValid()));
			})
			.Then(TEXT("A soft pointer write reads back as the hard pointer"), [&]()
			{
				UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UAnimSequence::StaticClass(), TEXT("SoftWriteSequence")));
				const TSoftObjectPtr<UAnimSequence> SoftSequence(Sequence);
				const FUAFInputVariableReference AnimRef = FUAFInputVariableReference::FromName("Anim", SharedVariables);

				ASSERT_THAT(IsTrue(Component->SetVariable(AnimRef, SoftSequence)));

				TObjectPtr<UAnimSequence> ReadBack = nullptr;
				ASSERT_THAT(IsTrue(Component->GetVariable(AnimRef, ReadBack)));
				ASSERT_THAT(IsTrue(ReadBack == Sequence));

				// A soft pointer of an unrelated class is rejected and the value stands
				const TSoftObjectPtr<UUAFSystem> WrongClass(System);
				ASSERT_THAT(IsFalse(Component->SetVariable(AnimRef, WrongClass)));
				ReadBack = nullptr;
				ASSERT_THAT(IsTrue(Component->GetVariable(AnimRef, ReadBack)));
				ASSERT_THAT(IsTrue(ReadBack == Sequence));
			});
	}

	// Pose input bindings feed Input-scope bundles only, including through a name-only reference.
	// A bundle left Internal is neither bound nor written.
	TEST_METHOD(SetInputBinding_FeedsOnlyInputScopeBundles)
	{
		TestCommandBuilder
			.Do(TEXT("Author Input and Internal value bundle variables"), [&]()
			{
				SharedVariables = CastChecked<UUAFSharedVariables>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_PoseInputScopes")));
				for (const TPair<const TCHAR*, EUAFVariableScope>& Variable : { TPair<const TCHAR*, EUAFVariableScope>(TEXT("InputPose"), EUAFVariableScope::Input), TPair<const TCHAR*, EUAFVariableScope>(TEXT("NameOnlyPose"), EUAFVariableScope::Input), TPair<const TCHAR*, EUAFVariableScope>(TEXT("InternalPose"), EUAFVariableScope::Internal) })
				{
					UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(SharedVariables, FAnimNextParamType::GetType<FUAFValueBundle>(), Variable.Key, FString());
					ASSERT_THAT(IsNotNull(Entry));
					IUAFRigVMVariableInterface* VariableInterface = Entry;
					ASSERT_THAT(IsTrue(VariableInterface->SetVariableScope(Variable.Value)));
				}
				CastChecked<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables))->RecompileVM();

				System = CastChecked<UUAFSystem>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("Sys_PoseInputScopes")));
				ASSERT_THAT(IsNotNull(UAFTestsUtilities::AddSharedVariables(System, SharedVariables)));
			})
			.Then(TEXT("Bind a skeletal mesh to both bundles and run a frame"), [&]()
			{
				Actor = EditorActorSubsystem->SpawnActorFromClass(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(Actor));
				USkeletalMeshComponent* Mesh = NewObject<USkeletalMeshComponent>(Actor);
				Actor->AddInstanceComponent(Mesh);
				Mesh->RegisterComponent();

				Component = NewObject<UUAFComponent>(Actor);
				TInstancedStruct<FUAFSystemFactoryAsset> AssetData = TInstancedStruct<FUAFSystemFactoryAsset_System>::Make(System);
				Component->SetAsset(MoveTemp(AssetData));
				Actor->AddInstanceComponent(Component);
				Component->RegisterComponent();
				ASSERT_THAT(IsTrue(Component->GetSystemReference().IsValid()));

				Component->BlueprintSetInputBinding(FUAFInputVariableReference::FromName(TEXT("InputPose"), SharedVariables), Mesh);
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				const FUAFInputVariableReference NameOnlyPose(FAnimNextVariableReference(FName(TEXT("NameOnlyPose"))));
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
				Component->BlueprintSetInputBinding(NameOnlyPose, Mesh);
				TestRunner->AddExpectedError(TEXT("Cannot bind 'InternalPose'"), EAutomationExpectedErrorFlags::Contains, 1);
				Component->BlueprintSetInputBinding(FUAFInputVariableReference::FromName(TEXT("InternalPose"), SharedVariables), Mesh);
				Component->SystemReference.RunEvent(FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName, 0.1f);
			})
			.Then(TEXT("Only the Input bundle reads the mesh pose"), [&]()
			{
				bool bInputIsRefPose = true;
				ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Component->SystemReference.ReadVariable(FUAFInputVariableReference::FromName(TEXT("InputPose"), SharedVariables),
					FAnimNextParamType::GetType<FUAFValueBundle>(), [&bInputIsRefPose](TConstArrayView<uint8> Data)
					{
						bInputIsRefPose = reinterpret_cast<const FUAFValueBundle*>(Data.GetData())->IsRefPose();
					})));
				ASSERT_THAT(IsFalse(bInputIsRefPose));

				bool bNameOnlyIsRefPose = true;
				ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Component->SystemReference.ReadVariable(FUAFInputVariableReference::FromName(TEXT("NameOnlyPose"), SharedVariables),
					FAnimNextParamType::GetType<FUAFValueBundle>(), [&bNameOnlyIsRefPose](TConstArrayView<uint8> Data)
					{
						bNameOnlyIsRefPose = reinterpret_cast<const FUAFValueBundle*>(Data.GetData())->IsRefPose();
					})));
				ASSERT_THAT(IsFalse(bNameOnlyIsRefPose));

				bool bInternalIsRefPose = false;
				ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Component->SystemReference.DebugReadInternalVariable(FAnimNextVariableReference::FromName(TEXT("InternalPose"), SharedVariables),
					FAnimNextParamType::GetType<FUAFValueBundle>(), [&bInternalIsRefPose](TConstArrayView<uint8> Data)
					{
						bInternalIsRefPose = reinterpret_cast<const FUAFValueBundle*>(Data.GetData())->IsRefPose();
					})));
				ASSERT_THAT(IsTrue(bInternalIsRefPose));
			});
	}

	// Moving a variable between assets must preserve its scope (the binary access bridge
	// cannot express Input) and its binding. The binding is only accepted once the moved entry
	// is Input scope.
	TEST_METHOD(MoveVariableToAsset_PreservesInputScopeAndBinding)
	{
		TestCommandBuilder
			.Do(TEXT("Author a bound Input variable and a move target"), [&]()
			{
				SharedVariables = CastChecked<UUAFSharedVariables>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_MoveSource")));
				AddScopedVariable(TEXT("BoundVar"), TEXT("1.0"), EUAFVariableScope::Input);

				UAnimNextVariableEntry* Entry = CastChecked<UAnimNextVariableEntry>(UAFTestsUtilities::FindEntryByName(SharedVariables, TEXT("BoundVar")));
				IUAFRigVMVariableInterface* EntryInterface = Entry;
				EntryInterface->SetBindingType(FAnimNextUniversalObjectLocatorBindingData::StaticStruct(), /*bSetupUndoRedo=*/ false);
				ASSERT_THAT(IsTrue(EntryInterface->GetBinding().IsValid()));

				MoveTargetAsset = CastChecked<UUAFSharedVariables>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_MoveTarget")));
			})
			.Then(TEXT("Move preserves Input scope and the binding"), [&]()
			{
				UAnimNextVariableEntry* Entry = CastChecked<UAnimNextVariableEntry>(UAFTestsUtilities::FindEntryByName(SharedVariables, TEXT("BoundVar")));
				UAnimNextVariableEntry* MovedEntry = UE::UAF::UncookedOnly::FUtils::MoveVariableToAsset(Entry, MoveTargetAsset, /*bSetupUndoRedo=*/ false, /*bPrintPythonCommands=*/ false);
				ASSERT_THAT(IsNotNull(MovedEntry));

				IUAFRigVMVariableInterface* MovedInterface = MovedEntry;
				ASSERT_THAT(AreEqual(EUAFVariableScope::Input, MovedInterface->GetVariableScope()));
				ASSERT_THAT(IsTrue(MovedInterface->GetBinding().IsValid()));

				ObjectTools::DeleteSingleObject(MoveTargetAsset);
				MoveTargetAsset = nullptr;
			});
	}

	// A binding to another asset's Local variable can never resolve at runtime, so it must
	// not validate; the same variable is a legal source within its own asset.
	TEST_METHOD(BindingValidation_RejectsCrossAssetLocalVariable)
	{
		TestCommandBuilder
			.Do(TEXT("A Local variable of another asset does not validate as a binding source"), [&]()
			{
				SharedVariables = CastChecked<UUAFSharedVariables>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_BindingSource")));
				AddScopedVariable(TEXT("L"), TEXT("1.0"), EUAFVariableScope::Local);

				System = CastChecked<UUAFSystem>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("Sys_BindingUser")));

				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Variable;
				Binding.SourceVariable = FAnimNextVariableReference::FromName(TEXT("L"), SharedVariables);

				using namespace UE::UAF::UncookedOnly;
				const EBindingValidationResult CrossAssetResult = BindingPropertyUtils::Validation::ValidatePropertyBinding(Binding, FAnimNextParamType::GetType<float>(), System);
				ASSERT_THAT(IsFalse(CrossAssetResult == EBindingValidationResult::Valid));

				const EBindingValidationResult OwnAssetResult = BindingPropertyUtils::Validation::ValidatePropertyBinding(Binding, FAnimNextParamType::GetType<float>(), SharedVariables);
				ASSERT_THAT(IsTrue(OwnAssetResult == EBindingValidationResult::Valid));
			});
	}

	// The deprecated name-only Blueprint Set Variable node passes a provider-less
	// reference; the external write path must resolve the bare name against the module's
	// registered Input providers.
	TEST_METHOD(DeprecatedNameOnlySet_ResolvesAgainstInputProviders)
	{
		TestCommandBuilder
			.Do(TEXT("Author a referenced provider with an Input variable"), [&]()
			{
				UObject* SharedObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(), UUAFSharedVariables::StaticClass(), TEXT("SV_NameOnly"));
				SharedVariables = CastChecked<UUAFSharedVariables>(SharedObject);
				AddScopedVariable(TEXT("InputVar"), TEXT("1.0"), EUAFVariableScope::Input);

				IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables));
				ASSERT_THAT(IsNotNull(ClientHost));
				ClientHost->RecompileVM();

				UObject* SystemObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), TEXT("Sys_NameOnly"));
				System = CastChecked<UUAFSystem>(SystemObject);

				UUAFRigVMAssetEditorData* SystemEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(System);
				ASSERT_THAT(IsNotNull(SystemEditorData));
				ASSERT_THAT(IsNotNull(SystemEditorData->AddSharedVariables(SharedVariables)));
			})
			.Then(TEXT("Run the system on a spawned component"), [&]()
			{
				Actor = EditorActorSubsystem->SpawnActorFromClass(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(Actor));

				Component = NewObject<UUAFComponent>(Actor);
				ASSERT_THAT(IsNotNull(Component));

				TInstancedStruct<FUAFSystemFactoryAsset> AssetData = TInstancedStruct<FUAFSystemFactoryAsset_System>::Make(System);
				Component->SetAsset(MoveTemp(AssetData));
				Actor->AddInstanceComponent(Component);
				Component->RegisterComponent();
				ASSERT_THAT(IsTrue(Component->GetSystemReference().IsValid()));
			})
			.Then(TEXT("A name-only write resolves to the registered Input provider"), [&]()
			{
				// The exact reference shape the deprecated thunk constructs
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				const FUAFInputVariableReference NameOnlyRef((FAnimNextVariableReference(TEXT("InputVar"))));
				PRAGMA_ENABLE_DEPRECATION_WARNINGS

				ASSERT_THAT(IsTrue(Component->SetVariable(NameOnlyRef, 7.0f)));

				const FUAFInputVariableReference QualifiedRef = FUAFInputVariableReference::FromName(TEXT("InputVar"), SharedVariables);
				float Value = 0.0f;
				ASSERT_THAT(IsTrue(Component->GetVariable(QualifiedRef, Value)));
				ASSERT_THAT(IsTrue(Value == 7.0f));
			});
	}
};

} // namespace UE::UAF::Tests

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
