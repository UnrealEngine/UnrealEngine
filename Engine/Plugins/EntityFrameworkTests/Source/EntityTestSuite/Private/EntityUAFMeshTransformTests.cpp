// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletalAnimationTests.h"
#include "EntityTestSuite.test_uaf_system_animation.gen.ipp"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraph.has_skeletal_animation.gen.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"
#include "VerseModifierStackTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Tests/EnsureScope.h"
#include "Utils/ContentScopeRepository.h"

namespace verse
{
TEST_UAF_SYSTEM_ANIMATION_IMPL()
}

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER && WITH_DEV_AUTOMATION_TESTS

#include "AnimNextRigVMAssetEditorData.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/UAFWeakSystemReference.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/Nodes/RigVMVariableNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "UncookedOnlyUtils.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFOutputVariableReference.h"
#include "Variables/UAFVariableScope.h"

namespace FEntityTest
{
BEGIN_DEFINE_SPEC(FSkeletalAnimation_UAFMeshTransform, "SceneGraph.SkeletalAnimation(EditorOnly).UAFMeshTransform", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FTestEntity
{
	verse::entity* Entity = nullptr;
	verse::transform_component* TransformComponent = nullptr;
	verse::test_skeletal_mesh_component* MeshComponent = nullptr;
};

struct FTransforms
{
	FTransform Mesh;
	FTransform Host;
};

static constexpr const TCHAR* MeshVariableName = TEXT("MeshXform");
static constexpr const TCHAR* HostVariableName = TEXT("HostXform");
static constexpr const TCHAR* InitializeMeshVariableName = TEXT("InitializeMeshXform");
static constexpr const TCHAR* InitializeHostVariableName = TEXT("InitializeHostXform");

FSetupEntityNetTests SetupNetTests;

FTestEntity ServerEntity;
uint32 ClientId = 0;
TSharedPtr<UE::Net::FTestWorlds> TestWorld;

verse::simulation_entity* ServerSimulation = nullptr;

TArray<TUniquePtr<UE::Net::FScopedCVarOverrideInt>> TempCVars;

// Writes Get Mesh Transform and Get Host Transform into Output variables on every pre-physics event and once on Initialize
TStrongObjectPtr<UUAFSystem> System;
verse::test_uaf_system_animation* ServerAnimation = nullptr;

TUniquePtr<FEnsureScope> ExpectedEnsureScope;

bool AddOutputFromNode(URigVMController* InController, const TCHAR* InUnitPath, const TCHAR* InVariableName, const FString& InExecuteSource, FString& OutExecuteSink);
void CreateSystem();
void AddAnimationToServerMesh();
bool ReadClientTransforms(FTransforms& OutTransforms, const TCHAR* InMeshVariableName = MeshVariableName, const TCHAR* InHostVariableName = HostVariableName) const;
bool WaitForClientTransforms(const FTransform& InExpected);

END_DEFINE_SPEC(FSkeletalAnimation_UAFMeshTransform)

bool FSkeletalAnimation_UAFMeshTransform::AddOutputFromNode(URigVMController* InController, const TCHAR* InUnitPath, const TCHAR* InVariableName, const FString& InExecuteSource, FString& OutExecuteSink)
{
	UUAFRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData(System.Get());
	IUAFRigVMVariableInterface* Variable = EditorData->AddVariable(InVariableName, FAnimNextParamType::GetType<FTransform>(), FString());
	if (Variable == nullptr || !Variable->SetVariableScope(EUAFVariableScope::Output))
	{
		return false;
	}

	URigVMUnitNode* GetNode = InController->AddUnitNodeFromStructPath(InUnitPath, TEXT("Execute"), FVector2D::ZeroVector, FString(), false);
	URigVMVariableNode* SetNode = InController->AddVariableNode(InVariableName, TEXT("FTransform"), TBaseStructure<FTransform>::Get(), false, FString(), FVector2D::ZeroVector, FString(), false);
	if (GetNode == nullptr || SetNode == nullptr)
	{
		return false;
	}

	// Callers may pass the same string as source and sink to chain nodes
	const FString ExecuteSink = SetNode->GetName() + TEXT(".ExecuteContext");
	const bool bLinked = InController->AddLink(InExecuteSource, ExecuteSink, false)
		&& InController->AddLink(GetNode->GetName() + TEXT(".Transform"), SetNode->GetName() + TEXT(".Value"), false);
	OutExecuteSink = ExecuteSink;
	return bLinked;
}

void FSkeletalAnimation_UAFMeshTransform::CreateSystem()
{
	// test_uaf_system_animation plays the asset at this path
	UFactory* Factory = NewObject<UUAFSystemFactory>();
	UPackage* Package = CreatePackage(TEXT("/Temp/UAFMeshTransformTestSystem"));
	System.Reset(CastChecked<UUAFSystem>(Factory->FactoryCreateNew(UUAFSystem::StaticClass(), Package, TEXT("UAFMeshTransformTestSystem"), RF_Public | RF_Standalone, nullptr, GWarn)));

	IRigVMClientHost* Host = CastChecked<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(System.Get()));
	URigVMController* Controller = Host->GetControllerByName(TEXT("RigVMGraph"));
	FString Sink;
	TestTrue(TEXT("Get Mesh Transform writes MeshXform"), AddOutputFromNode(Controller, TEXT("/Script/UAF.RigUnit_GetMeshTransform"), MeshVariableName, TEXT("RigUnit_AnimNextPrePhysicsEvent.ExecuteContext"), Sink));
	TestTrue(TEXT("Get Host Transform writes HostXform"), AddOutputFromNode(Controller, TEXT("/Script/UAF.RigUnit_GetActorTransform"), HostVariableName, Sink, Sink));

	// New systems start with an Initialize node, and a graph allows only one
	const UScriptStruct* InitializeEventStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/UAF.RigUnit_AnimNextInitializeEvent"));
	URigVMNode* InitializeNode = nullptr;
	for (URigVMNode* Node : Controller->GetGraph()->GetNodes())
	{
		const URigVMUnitNode* UnitNode = Cast<URigVMUnitNode>(Node);
		if (UnitNode != nullptr && InitializeEventStruct != nullptr && UnitNode->GetScriptStruct() == InitializeEventStruct)
		{
			InitializeNode = Node;
			break;
		}
	}
	if (InitializeNode == nullptr)
	{
		InitializeNode = Controller->AddUnitNodeFromStructPath(TEXT("/Script/UAF.RigUnit_AnimNextInitializeEvent"), TEXT("Execute"), FVector2D::ZeroVector, FString(), false);
	}
	TestNotNull(TEXT("Graph has an Initialize event"), InitializeNode);
	if (InitializeNode != nullptr)
	{
		TestTrue(TEXT("Get Mesh Transform writes InitializeMeshXform"), AddOutputFromNode(Controller, TEXT("/Script/UAF.RigUnit_GetMeshTransform"), InitializeMeshVariableName, InitializeNode->GetName() + TEXT(".ExecuteContext"), Sink));
		TestTrue(TEXT("Get Host Transform writes InitializeHostXform"), AddOutputFromNode(Controller, TEXT("/Script/UAF.RigUnit_GetActorTransform"), InitializeHostVariableName, Sink, Sink));
	}

	Host->RecompileVM();
	TestNotNull(TEXT("System compiled"), System->GetRigVM());
}

void FSkeletalAnimation_UAFMeshTransform::AddAnimationToServerMesh()
{
	{
		// Content scope is load-bearing: it determines the world in which a modifier is bound to for replication/Mass
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
		ServerAnimation = NewObject<verse::test_uaf_system_animation>();

		TInterfaceInstance<verse::has_skeletal_animation> HasSkeletalAnimation(ServerEntity.MeshComponent);
		auto ModifierStack = HasSkeletalAnimation->GetSkeletalAnimation(verse::FExecutionContext::GetActiveContext());
		ServerAnimation->Cancelable = verse::FModifierStackTestUtils::AddModifier(*ModifierStack, ServerAnimation);
	}

	// Tick outside the server scope so the client copy binds to the client world. A lookup before replication fires an ensure.
	TestWorld->TickAll();
}

bool FSkeletalAnimation_UAFMeshTransform::ReadClientTransforms(FTransforms& OutTransforms, const TCHAR* InMeshVariableName, const TCHAR* InHostVariableName) const
{
	// Dedicated servers skip animation work, so the system only runs on the client
	verse::test_uaf_system_animation* ClientAnimation = TestWorld->FindReplicatedObjectOnClient(ServerAnimation, ClientId);
	const FUAFWeakSystemReference RunningSystem = ClientAnimation != nullptr ? ClientAnimation->GetUAFSystem() : FUAFWeakSystemReference();
	if (!RunningSystem.IsValid())
	{
		return false;
	}

	const auto ReadOutput = [&RunningSystem, this](const TCHAR* InVariableName, FTransform& OutTransform)
	{
		return RunningSystem.ReadVariable(FUAFOutputVariableReference::FromName(InVariableName, System.Get()), FAnimNextParamType::GetType<FTransform>(),
			[&OutTransform](TConstArrayView<uint8> InData)
			{
				OutTransform = *reinterpret_cast<const FTransform*>(InData.GetData());
			}) == EPropertyBagResult::Success;
	};
	return ReadOutput(InMeshVariableName, OutTransforms.Mesh) && ReadOutput(InHostVariableName, OutTransforms.Host);
}

bool FSkeletalAnimation_UAFMeshTransform::WaitForClientTransforms(const FTransform& InExpected)
{
	return TestWorld->TickUntil([this, &InExpected]()
	{
		FTransforms Actual;
		return ReadClientTransforms(Actual) && Actual.Mesh.Equals(InExpected, UE_KINDA_SMALL_NUMBER) && Actual.Host.Equals(InExpected, UE_KINDA_SMALL_NUMBER);
	});
}

void FSkeletalAnimation_UAFMeshTransform::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		// Disable false negative that can occur in some environments
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("CommonUI.Debug.CheckGameViewportClientValid"), 0));

		// Use world time rather than GetSecondsSinceEpoch as we are running within a 'frame' and the transaction is not exited
		TempCVars.Add(MakeUnique<UE::Net::FScopedCVarOverrideInt>(TEXT("Entity.Modifiers.UseWorldTimeForEntityTimers"), 1));

		// The replication_component ensures when it cannot add a replicated physics_scene_component to an entity
		AddExpectedMessagePlain(TEXT("already exist on this entity"), EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedErrorPlain(TEXT("RegisterComponentsToEntity failed to add"), EAutomationExpectedErrorFlags::Contains, -1);
		ExpectedEnsureScope = MakeUnique<FEnsureScope>([](const FEnsureHandlerArgs& Args)
		{
			return Args.Message != nullptr && FCString::Strstr(Args.Message, TEXT("Could not add components to entity")) != nullptr;
		});

		CreateSystem();

		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();
		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(TestWorld->Server.GetTestContext().World);
		TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));

		// Make an always relevant entity parented to the SimEntity
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);
			ServerEntity.Entity = NewObject<verse::entity>(TestWorld->Server.GetTestContext().World);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create server entity"), ServerEntity.Entity);

			ServerSimulation->AddEntitiesNative({ ServerEntity.Entity });

			ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component on the server entity"), FEntityAutomationAccess::CreateComponent<verse::replication_component>(ServerEntity.Entity));

			ServerEntity.TransformComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create transform component on the server"), ServerEntity.TransformComponent);

			ServerEntity.MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_skeletal_mesh_component>(ServerEntity.Entity);
			ENTITY_TEST_NOT_NULL(TEXT("Unable to create mesh component on the server"), ServerEntity.MeshComponent);
		}

		TestWorld->TickAll();

		// Ensure any loads are done for our mesh
		FlushAsyncLoading();
	});

	AfterEach([this]()
	{
		TempCVars.Reset();

		if (ServerAnimation)
		{
			verse::FModifierStackTestUtils::CancelModifier(ServerAnimation->Cancelable);
			ServerAnimation = nullptr;
		}

		if (ServerEntity.Entity)
		{
			ServerEntity.Entity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ServerEntity.Entity);
			ServerEntity = {};
		}

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;

		SetupNetTests.AfterEach();

		// Free the fixed path for the next test
		if (System.IsValid())
		{
			System->ClearFlags(RF_Public | RF_Standalone);
			System->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
			System->MarkAsGarbage();
			System.Reset();
		}

		ExpectedEnsureScope.Reset();
	});

	Describe("Get Mesh Transform and Get Host Transform on an entity-hosted uaf_system", [this]()
	{
		const FTransform TransformA(FRotator(0.0, 30.0, 0.0), FVector(100.0, 200.0, 50.0), FVector(1.5));
		const FTransform TransformB(FRotator(10.0, -60.0, 0.0), FVector(-300.0, 25.0, 10.0), FVector(2.0));

		It("reads the entity's world transform", [this, TransformA]()
		{
			ServerEntity.TransformComponent->SetGlobalFTransform(TransformA);
			AddAnimationToServerMesh();

			TestTrue(TEXT("Client system reports the entity transform for mesh and host"), WaitForClientTransforms(TransformA));
		});

		It("reads the entity's world transform during Initialize", [this, TransformA]()
		{
			ServerEntity.TransformComponent->SetGlobalFTransform(TransformA);
			AddAnimationToServerMesh();
			TestTrue(TEXT("Client system ran"), WaitForClientTransforms(TransformA));

			FTransforms Actual;
			TestTrue(TEXT("Initialize outputs are readable"), ReadClientTransforms(Actual, InitializeMeshVariableName, InitializeHostVariableName));
			TestTrue(TEXT("Get Mesh Transform matches the entity during Initialize"), Actual.Mesh.Equals(TransformA, UE_KINDA_SMALL_NUMBER));
			TestTrue(TEXT("Get Host Transform matches the entity during Initialize"), Actual.Host.Equals(TransformA, UE_KINDA_SMALL_NUMBER));
		});

		It("reports a move on the same frame the client sees it", [this, TransformA, TransformB]()
		{
			ServerEntity.TransformComponent->SetGlobalFTransform(TransformA);
			AddAnimationToServerMesh();
			TestTrue(TEXT("Client system reports the initial entity transform"), WaitForClientTransforms(TransformA));

			verse::transform_component* ClientTransform = TestWorld->FindReplicatedObjectOnClient(ServerEntity.TransformComponent, ClientId);
			TestNotNull(TEXT("Client transform component replicated"), ClientTransform);
			if (ClientTransform == nullptr)
			{
				return;
			}

			ServerEntity.TransformComponent->SetGlobalFTransform(TransformB);
			TestTrue(TEXT("Client entity receives the move"), TestWorld->TickUntil([ClientTransform, &TransformB]()
			{
				return ClientTransform->GetLocalFTransform().Equals(TransformB, UE_KINDA_SMALL_NUMBER);
			}));

			FTransforms Actual;
			TestTrue(TEXT("Client system outputs are readable"), ReadClientTransforms(Actual));
			TestTrue(TEXT("Get Mesh Transform matches the move in the same frame"), Actual.Mesh.Equals(TransformB, UE_KINDA_SMALL_NUMBER));
			TestTrue(TEXT("Get Host Transform matches the move in the same frame"), Actual.Host.Equals(TransformB, UE_KINDA_SMALL_NUMBER));
		});
	});
}

} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
