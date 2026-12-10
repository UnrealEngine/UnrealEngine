// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Elements/PCGAddVersePackedMesh.h"
#include "Elements/PCGAddVerseStaticMeshComponents.h"
#include "Elements/PCGCreateVerseEntity.h"
#include "Elements/PCGSpawnStaticMeshEntities.h"
#include "Engine/World.h"
#include "Entity.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "Metadata/PCGMetadata.h"
#include "Misc/AutomationTest.h"
#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGPin.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphUtil.h"
#include "Templates/UniquePtr.h"
#include "Tests/PCGEntityTestExecutionSource.h"
#include "Tests/PCGEntityTestHelpers.h"
#include "Tests/PCGTestsCommon.h"
#include "UObject/SoftObjectPath.h"

// Tests (12): each entity node in a game world, on a server with an execution state whose output replicates or not, and on a client.
// | Test                                                     | Node                       | Expected
// | <Node>.Server.LeavesReplicationOnWhenTheOutputReplicates | each of the 4 entity nodes | no generated entity has replication disabled
// | <Node>.Server.KeepsEveryEntityLocalWhenTheOutputDoesNot  | each of the 4 entity nodes | every generated entity: transient replication_component, disabled
// | <Node>.Client.KeepsEveryEntityLocal                      | each of the 4 entity nodes | the same, whatever the execution state says
// | AddPackedMesh.Server.RefusesWhenTheOutputWouldReplicate  | Add Packed Mesh            | instead of LeavesReplicationOn...: graph error, no entity

namespace PCGReplicateGeneratedOutputTests
{
	static const FSoftObjectPath VerseCubePath(TEXT("/VerseEngineAssets/Cube.Cube"));
	static const FSoftObjectPath EngineCubePath(TEXT("/Engine/BasicShapes/Cube.Cube"));

	class FFixture
	{
	public:
		FFixture(bool bClient, bool bShouldGeneratedOutputBeReplicated)
		{
			World = PCGEntityTestHelpers::CreateTestWorld(EWorldType::Game);
			// Without a net driver, a world derives its net mode from its next URL.
			World->NextURL = bClient ? TEXT("127.0.0.1") : TEXT("?listen");
			TestData.TestPCGComponent = PCGEntityTestHelpers::CreateExecutionSource(*World);
			Source = NewObject<UPCGEntityTestExecutionSource>(TestData.TestPCGComponent);
			Source->Initialize(*TestData.TestPCGComponent, bShouldGeneratedOutputBeReplicated);
			RootEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(FName("ReplicateGeneratedOutputRoot")));
		}

		~FFixture()
		{
			PCGEntityTestHelpers::DestroyTestWorld(World);
		}

		template <typename T>
		T* UseSettings()
		{
			TestData.InputData.TaggedData.RemoveAll([](const FPCGTaggedData& Tagged) { return Tagged.Pin == FName("Settings"); });
			T* Settings = PCGTestsCommon::GenerateSettings<T>(TestData);
			Settings->RootEntity = TSoftObjectPtr<UObject>(RootEntity);
			return Settings;
		}

		template <typename T>
		void SelectMeshByAttribute(T& Settings)
		{
			Settings.template SetMeshSelector<FPCGMeshSelectorByAttributeStruct>().MeshAttribute.SetAttributeName(FName("Mesh"));
		}

		void AddPoints(int32 NumPoints, const FSoftObjectPath& MeshPath)
		{
			UPCGBasePointData* Points = PCGTestsCommon::CreateRandomPointData<UPCGPointArrayData>(NumPoints, TestData.Seed);
			TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				Transforms[Index] = FTransform(FQuat::Identity, FVector(200.0 * Index, 0.0, 0.0));
			}
			Points->Metadata->CreateAttribute<FSoftObjectPath>(FName("Mesh"), MeshPath, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);

			FPCGTaggedData& Tagged = TestData.InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = Points;
			Tagged.Pin = PCGPinConstants::DefaultInputLabel;
		}

		void Execute()
		{
			FPCGElementPtr Element = TestData.Settings->GetElement();
			TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
			Context->ExecutionSource = Source;
			while (!Element->Execute(Context.Get()))
			{
				if (Context->bIsPaused)
				{
					FlushAsyncLoading();
					Context->bIsPaused = false;
				}
			}
			FPCGContext::Release(Context.Release());
		}

		/** The entities the node generated under the root, how many have replication disabled, and how many of those by a transient replication_component. */
		void CountDisabledReplication(int32& OutEntities, int32& OutDisabled, int32& OutDisabledTransient) const
		{
			OutEntities = OutDisabled = OutDisabledTransient = 0;
			for (const TNonNullPtr<verse::entity>& Child : RootEntity->GetEntities())
			{
				++OutEntities;
				const verse::replication_component* ReplicationComponent = Child->GetComponentByType<verse::replication_component>();
				if (ReplicationComponent && !ReplicationComponent->IsReplicationEnabled())
				{
					++OutDisabled;
					OutDisabledTransient += ReplicationComponent->HasAnyFlags(RF_Transient) ? 1 : 0;
				}
			}
		}

		PCGTestsCommon::FTestData TestData;
		UWorld* World = nullptr;
		UPCGEntityTestExecutionSource* Source = nullptr;
		verse::entity* RootEntity = nullptr;
	};

	static void SetUpNode(FFixture& Fixture, const FString& Node)
	{
		if (Node == TEXT("CreateVerseEntity"))
		{
			Fixture.UseSettings<UPCGCreateVerseEntity>();
		}
		else if (Node == TEXT("SpawnStaticMeshEntities"))
		{
			Fixture.SelectMeshByAttribute(*Fixture.UseSettings<UPCGSpawnStaticMeshEntitiesSettings>());
			Fixture.AddPoints(3, VerseCubePath);
		}
		else if (Node == TEXT("AddPackedMesh"))
		{
			Fixture.SelectMeshByAttribute(*Fixture.UseSettings<UPCGAddVersePackedMeshSettings>());
			Fixture.AddPoints(3, EngineCubePath);
		}
		else if (Node == TEXT("AddStaticMeshEntities"))
		{
			Fixture.UseSettings<UPCGAddVerseStaticMeshComponent>()->StaticMeshSelector.SetAttributeName(FName("Mesh"));
			Fixture.AddPoints(3, VerseCubePath);
		}
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FPCGReplicateGeneratedOutputTest, "Plugins.PCG.SceneGraph.ReplicateGeneratedOutput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FPCGReplicateGeneratedOutputTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Node : { TEXT("CreateVerseEntity"), TEXT("SpawnStaticMeshEntities"), TEXT("AddPackedMesh"), TEXT("AddStaticMeshEntities") })
	{
		const TCHAR* ServerReplicatesCase = FCString::Strcmp(Node, TEXT("AddPackedMesh")) == 0 ? TEXT("RefusesWhenTheOutputWouldReplicate") : TEXT("LeavesReplicationOnWhenTheOutputReplicates");
		OutBeautifiedNames.Add(FString::Printf(TEXT("%s.Server.%s"), Node, ServerReplicatesCase));
		OutTestCommands.Add(FString::Printf(TEXT("%s Server 1"), Node));
		OutBeautifiedNames.Add(FString::Printf(TEXT("%s.Server.KeepsEveryEntityLocalWhenTheOutputDoesNot"), Node));
		OutTestCommands.Add(FString::Printf(TEXT("%s Server 0"), Node));
		OutBeautifiedNames.Add(FString::Printf(TEXT("%s.Client.KeepsEveryEntityLocal"), Node));
		OutTestCommands.Add(FString::Printf(TEXT("%s Client 1"), Node));
	}
}

bool FPCGReplicateGeneratedOutputTest::RunTest(const FString& Parameters)
{
	using namespace PCGReplicateGeneratedOutputTests;

	TArray<FString> Arguments;
	Parameters.ParseIntoArray(Arguments, TEXT(" "));
	UTEST_EQUAL("Parameters", Arguments.Num(), 3);
	const bool bClient = Arguments[1] == TEXT("Client");
	const bool bShouldGeneratedOutputBeReplicated = Arguments[2] == TEXT("1");

	FFixture Fixture(bClient, bShouldGeneratedOutputBeReplicated);
	UTEST_TRUE("The world has the expected net mode", Fixture.World->GetNetMode() == (bClient ? NM_Client : NM_ListenServer));
	SetUpNode(Fixture, Arguments[0]);
	const bool bRefused = Arguments[0] == TEXT("AddPackedMesh") && !bClient && bShouldGeneratedOutputBeReplicated;
	if (bRefused)
	{
		AddExpectedError(TEXT("Packed meshes generated at runtime are not replicated"), EAutomationExpectedErrorFlags::Contains, 1);
	}
	Fixture.Execute();

	int32 NumEntities = 0;
	int32 NumDisabled = 0;
	int32 NumDisabledTransient = 0;
	Fixture.CountDisabledReplication(NumEntities, NumDisabled, NumDisabledTransient);
	if (bRefused)
	{
		UTEST_EQUAL("A packed mesh whose output would replicate is not baked", NumEntities, 0);
		return true;
	}
	UTEST_TRUE("The node generated entities under the root", NumEntities > 0);
	if (bClient || !bShouldGeneratedOutputBeReplicated)
	{
		UTEST_EQUAL("Every generated entity has replication disabled", NumDisabled, NumEntities);
		UTEST_EQUAL("Every disabling replication_component is transient, so it is never saved with the entity", NumDisabledTransient, NumEntities);
	}
	else
	{
		UTEST_EQUAL("No generated entity has replication disabled", NumDisabled, 0);
	}

	return true;
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
