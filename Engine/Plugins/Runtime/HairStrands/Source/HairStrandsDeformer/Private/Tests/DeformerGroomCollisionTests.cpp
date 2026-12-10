// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DeformerGroomDomainsSource.h"
#include "DeformerGroomInterfaceUtils.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GroomSolverComponent.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SkeletalRenderPublic.h"
#include "Tests/AutomationCommon.h"

namespace UE::Groom::CollisionTests
{
	/** An editor world with one GPU skinned collider and one drawn in ref pose by a static mesh object. */
	class FColliderWorld
	{
	public:
		bool Initialize(FAutomationTestBase& Test)
		{
			if (!FApp::CanEverRender())
			{
				Test.AddInfo(TEXT("Skipped: this process doesn't render."));
				return false;
			}

			USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
			if (!Test.TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
			{
				return false;
			}

			if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
			{
				Test.AddError(TEXT("Failed to create the test world."));
				return false;
			}

			UWorld* World = WorldWrapper.GetTestWorld();
			const bool bGPUSkinnedRendersStatic = false;
			const bool bRefPoseRendersStatic = true;
			GPUSkinnedCollider = AddCollider(*World, *SkeletalMesh, bGPUSkinnedRendersStatic);
			StaticCollider = AddCollider(*World, *SkeletalMesh, bRefPoseRendersStatic);
			FlushRenderingCommands();

			const FSkeletalMeshObject* GPUSkinnedMeshObject = GPUSkinnedCollider->MeshObject;
			const FSkeletalMeshObject* StaticMeshObject = StaticCollider->MeshObject;
			const bool bHasGPUSkinnedMeshObject = GPUSkinnedMeshObject && GPUSkinnedMeshObject->IsGPUSkinMesh();
			const bool bHasStaticMeshObject = StaticMeshObject && !StaticMeshObject->IsGPUSkinMesh();
			Test.TestTrue(TEXT("The GPU skinned collider has a GPU skin mesh object"), bHasGPUSkinnedMeshObject);
			Test.TestTrue(TEXT("The ref pose collider has a mesh object that is not GPU skinned"), bHasStaticMeshObject);
			return bHasGPUSkinnedMeshObject && bHasStaticMeshObject;
		}

		~FColliderWorld()
		{
			if (GPUSkinnedCollider)
			{
				GPUSkinnedCollider->UnregisterComponent();
			}

			if (StaticCollider)
			{
				StaticCollider->UnregisterComponent();
			}
		}

		UGroomSolverComponent* MakeSolver(USkeletalMeshComponent& Collider) const
		{
			UGroomSolverComponent* Solver = NewObject<UGroomSolverComponent>(WorldWrapper.GetTestWorld(), NAME_None, RF_Transient);
			Solver->AddCollisionComponent(&Collider, 0);
			return Solver;
		}

		USkeletalMeshComponent* GPUSkinnedCollider = nullptr;
		USkeletalMeshComponent* StaticCollider = nullptr;

	private:
		static USkeletalMeshComponent* AddCollider(UWorld& World, USkeletalMesh& SkeletalMesh, bool bRenderStatic)
		{
			USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(&World, NAME_None, RF_Transient);
			Component->SetSkeletalMeshAsset(&SkeletalMesh);
			Component->SetRenderStatic(bRenderStatic);
			Component->RegisterComponentWithWorld(&World);
			return Component;
		}

		FTestWorldWrapper WorldWrapper;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformerGroomCollisionNonGPUSkinColliderTest, "System.Plugins.HairStrands.Deformer.Collision.NonGPUSkinColliderIsSkipped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformerGroomCollisionNonGPUSkinColliderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Groom::CollisionTests;

	FColliderWorld World;
	if (!World.Initialize(*this))
	{
		return !HasAnyErrors();
	}

	const UOptimusGroomCollisionComponentSource* ComponentSource = GetDefault<UOptimusGroomCollisionComponentSource>();
	const UGroomSolverComponent* GPUSkinnedSolver = World.MakeSolver(*World.GPUSkinnedCollider);
	const UGroomSolverComponent* StaticSolver = World.MakeSolver(*World.StaticCollider);

	const int32 GPUSkinnedLOD = ComponentSource->GetLodIndex(GPUSkinnedSolver);
	TestTrue(TEXT("A GPU skinned collider reads its sections"), ComponentSource->GetDefaultNumInvocations(GPUSkinnedSolver, GPUSkinnedLOD) > 0);

	// The collision read can't read the geometry of a mesh object that isn't GPU skinned, so the collider has no invocation.
	const int32 StaticLOD = ComponentSource->GetLodIndex(StaticSolver);
	TestEqual(TEXT("A collider drawn in ref pose has no invocation"), ComponentSource->GetDefaultNumInvocations(StaticSolver, StaticLOD), 0u);

	TArray<int32> VertexCounts;
	ComponentSource->GetComponentElementCountsForExecutionDomain(UOptimusGroomCollisionComponentSource::FCollisionExecutionDomains::Vertices, StaticSolver, StaticLOD, VertexCounts);
	TestEqual(TEXT("A collider drawn in ref pose has no vertex invocation"), VertexCounts.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformerGroomCollisionLodKeyTest, "System.Plugins.HairStrands.Deformer.Collision.LodKeyTracksReadableColliders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformerGroomCollisionLodKeyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Groom::CollisionTests;

	FColliderWorld World;
	if (!World.Initialize(*this))
	{
		return !HasAnyErrors();
	}

	// Persistent buffers are sized from the element counts under this key: colliders at the same LOD but with different counts need different keys.
	const UOptimusGroomCollisionComponentSource* ComponentSource = GetDefault<UOptimusGroomCollisionComponentSource>();
	const int32 GPUSkinnedKey = ComponentSource->GetLodIndex(World.MakeSolver(*World.GPUSkinnedCollider));
	const int32 StaticKey = ComponentSource->GetLodIndex(World.MakeSolver(*World.StaticCollider));
	TestEqual(TEXT("Both colliders are at LOD 0"), World.GPUSkinnedCollider->GetPredictedLODLevel(), World.StaticCollider->GetPredictedLODLevel());
	TestNotEqual(TEXT("A readable collider and an unreadable one at the same LOD have different keys"), GPUSkinnedKey, StaticKey);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformerGroomCollisionRenderLodTest, "System.Plugins.HairStrands.Deformer.Collision.InvocationsUseRenderLOD",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformerGroomCollisionRenderLodTest::RunTest(const FString& Parameters)
{
	using namespace UE::Groom::CollisionTests;

	FColliderWorld World;
	if (!World.Initialize(*this))
	{
		return !HasAnyErrors();
	}

	// A predicted LOD past the mesh LODs is clamped to the last one when it is sent to the mesh object.
	USkeletalMeshComponent& Collider = *World.GPUSkinnedCollider;
	const int32 NumLODs = Collider.GetSkinnedAsset()->GetLODNum();
	Collider.SetPredictedLODLevel(NumLODs);
	const int32 RenderLOD = Collider.GetRenderLODIndex();
	if (!TestEqual(TEXT("The render LOD is clamped to the last LOD"), RenderLOD, NumLODs - 1))
	{
		return false;
	}

	const int32 NumSections = Collider.MeshObject->GetSkeletalMeshRenderData().LODRenderData[RenderLOD].RenderSections.Num();
	const UOptimusGroomCollisionComponentSource* ComponentSource = GetDefault<UOptimusGroomCollisionComponentSource>();
	const UGroomSolverComponent* Solver = World.MakeSolver(Collider);
	const int32 LodKey = ComponentSource->GetLodIndex(Solver);

	Collider.SetPredictedLODLevel(NumLODs - 1);
	TestEqual(TEXT("Predicted LODs that render the same LOD share a key"), ComponentSource->GetLodIndex(Solver), LodKey);
	Collider.SetPredictedLODLevel(NumLODs);

	TestEqual(TEXT("The collider has an invocation per section of the render LOD"), ComponentSource->GetDefaultNumInvocations(Solver, LodKey), static_cast<uint32>(NumSections));

	TArray<int32> VertexCounts;
	ComponentSource->GetComponentElementCountsForExecutionDomain(UOptimusGroomCollisionComponentSource::FCollisionExecutionDomains::Vertices, Solver, LodKey, VertexCounts);
	if (!TestEqual(TEXT("The collider has a vertex count per section of the render LOD"), VertexCounts.Num(), NumSections))
	{
		return false;
	}

	const FSkeletalMeshLODRenderData& RenderLODData = Collider.MeshObject->GetSkeletalMeshRenderData().LODRenderData[RenderLOD];
	for (int32 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
	{
		TestEqual(TEXT("Each vertex count is its render LOD section's"), VertexCounts[SectionIndex], static_cast<int32>(RenderLODData.RenderSections[SectionIndex].NumVertices));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
