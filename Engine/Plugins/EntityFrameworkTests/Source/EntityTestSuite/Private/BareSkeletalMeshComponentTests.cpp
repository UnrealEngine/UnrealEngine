// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorPosePublisher.h"
#include "Assets/AssetTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/BitArray.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntitySkeletalAnimationTests.h"
#include "EntityTestUtils.h"
#include "EntityTypes.h"
#include "GameFramework/Actor.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "SceneGraph.has_skeletal_animation.gen.h"
#include "SkinnedMeshTestUtils.h"
#include "Tests/EnsureScope.h"
#include "TransformEntityComponent.h"
#include "UObject/UObjectGlobals.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

// A bare skeletal mesh_component (what the digest reflects with Scene Graph animation off) has no has_skeletal_animation,
// so no modifier stack; FActorPosePublisher is its only pose source. Without a renderer no render data is built, so the
// tests check the pose source and the pose it wrote.
namespace FBareSkeletalMeshComponentTests
{
	using UE::EntitySkeletalAnimation::FActorPosePublisher;
	using UE::EntitySkeletalAnimation::FSkinnedMeshTestUtils;

	BEGIN_DEFINE_SPEC(FBareSkeletalMeshComponentSpec, "SceneGraph.MeshComponent.BareSkeletal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		UWorld* World = nullptr;
		USkeletalMesh* SkeletalMesh = nullptr;
		TArray<verse::entity*> Entities;
		AActor* SourceActor = nullptr;
		USkeletalMeshComponent* SourceMesh = nullptr;

		/** Entity with the skeletal cube on a plain mesh_component (the bare shape), initialized and in the scene. */
		verse::mesh_component* MakeBareMesh()
		{
			verse::entity* Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
			verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
			MeshAsset->SetAssetPath(SkeletalMesh->GetPathName());
			MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

			TArray<TNotNull<verse::component*>, TInlineAllocator<2>> Components;
			Components.Add(TransformComponent);
			Components.Add(MeshComponent);
			Entity->AddComponentsNative(Components);

			FEntityAutomationAccess::NotifyInitialize(Entity, World);
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
			Entities.Add(Entity);
			return MeshComponent;
		}

		/** Entity with the skeletal cube on test_skeletal_mesh_component (has_skeletal_animation). */
		verse::mesh_component* MakeAnimatedMesh()
		{
			verse::entity* Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			TArray<TNotNull<verse::component*>, TInlineAllocator<1>> Components;
			Components.Add(TransformComponent);
			Entity->AddComponentsNative(Components);
			verse::mesh_component* MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_skeletal_mesh_component>(Entity);

			FEntityAutomationAccess::NotifyInitialize(Entity, World);
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
			Entities.Add(Entity);
			return MeshComponent;
		}

		/** Actor whose USkeletalMeshComponent stands in for an Animation Blueprint driven pawn mesh. */
		void MakeSourceActor()
		{
			SourceActor = World->SpawnActor<AActor>();
			SourceMesh = NewObject<USkeletalMeshComponent>(SourceActor, NAME_None, RF_Transient);
			SourceMesh->SetSkeletalMesh(SkeletalMesh);
			SourceActor->SetRootComponent(SourceMesh);
			SourceMesh->RegisterComponent();
		}

		/**
		 * Source actor posed by hand: with animation off (set before registering) the component keeps the component space pose
		 * written here. Every bone is moved by InOffset; identity keeps the reference pose.
		 */
		void MakeDrivenSourceActor(const FTransform& InOffset)
		{
			SourceActor = World->SpawnActor<AActor>();
			SourceMesh = NewObject<USkeletalMeshComponent>(SourceActor, NAME_None, RF_Transient);
			SourceMesh->SetSkeletalMesh(SkeletalMesh);
			SourceMesh->SetEnableAnimation(false);
			SourceActor->SetRootComponent(SourceMesh);
			SourceMesh->RegisterComponent();

			for (FTransform& BoneTransform : SourceMesh->GetEditableComponentSpaceTransforms())
			{
				BoneTransform = BoneTransform * InOffset;
			}
			SourceMesh->ApplyEditedComponentSpaceTransforms();
		}

		/** Ticks the world so the publishers' systems run (tick functions run at most once per GFrameCounter). */
		void TickWorld(int32 InFrames)
		{
			for (int32 Frame = 0; Frame < InFrames; ++Frame)
			{
				++GFrameCounter;
				World->Tick(LEVELTICK_All, 1.0f / 30.0f);
			}
		}

		/** True if any bone of the pose the mesh would render differs from its reference pose. */
		static bool DiffersFromReferencePose(const FSkinnedMeshTestUtils::FRenderOutputPose& InPose)
		{
			for (int32 BoneIndex = 0; BoneIndex < InPose.LocalTransforms.Num(); ++BoneIndex)
			{
				if (!InPose.LocalTransforms[BoneIndex].Equals(InPose.RefLocalTransforms[BoneIndex], UE_KINDA_SMALL_NUMBER * 100.0f))
				{
					return true;
				}
			}
			return false;
		}
	END_DEFINE_SPEC(FBareSkeletalMeshComponentSpec)

	void FBareSkeletalMeshComponentSpec::Define()
	{
		BeforeEach([this]()
		{
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			World = TestContext->TestWorld;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
		});

		AfterEach([this]()
		{
			for (verse::entity* Entity : Entities)
			{
				FEntityTestHelpers::RemoveTedsEntityData(Entity);
				FEntityAutomationAccess::Shutdown(Entity, World);
			}
			Entities.Reset();
			if (SourceActor != nullptr)
			{
				SourceActor->Destroy();
			}
			SourceActor = nullptr;
			SourceMesh = nullptr;
			SkeletalMesh = nullptr;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			World = nullptr;
			TestContext.Reset();
		});

		Describe("Bare", [this]()
		{
			It("UsesTheSkinnedImplementationWithoutAModifierStack", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeBareMesh();
				ENTITY_TEST_FALSE(TEXT("A plain mesh_component does not implement has_skeletal_animation"), Mesh->GetClass()->ImplementsInterface(verse::has_skeletal_animation::StaticClass()));
				ENTITY_TEST_TRUE(TEXT("A skeletal asset selects the skinned implementation"), FSkinnedMeshTestUtils::IsSkinned(*Mesh));
				ENTITY_TEST_FALSE(TEXT("No modifier stack is bound"), FSkinnedMeshTestUtils::HasModifierStack(*Mesh));
			});

			It("RunsTheSimulationLifecycleWithoutEnsures", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Mesh = MakeBareMesh();
				verse::entity* Entity = Entities.Last();
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				ENTITY_TEST_TRUE(TEXT("Still skinned after re-initializing"), FSkinnedMeshTestUtils::IsSkinned(*Mesh));
				ENTITY_TEST_FALSE(TEXT("Still no modifier stack after re-initializing"), FSkinnedMeshTestUtils::HasModifierStack(*Mesh));
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});

			It("ReadsNoPoseWithoutAPublisher", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeBareMesh();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_FALSE(TEXT("Nothing renders into a bare mesh"), FActorPosePublisher::HasRenderOutput(Mesh));
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_FALSE(TEXT("The skinned implementation reads no system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Mesh).IsValid());
			});

			It("RejectsSocketQueriesOnBonesThePoseDoesNotHold", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
				const int32 NumBones = RefSkeleton.GetNum();
				ENTITY_TEST_TRUE(TEXT("The fixture has a bone besides the root"), NumBones >= 2);
				verse::mesh_component* Mesh = MakeBareMesh();
				const FMeshEntityComponentImpl* Implementation = Mesh->GetImplementationAs<FMeshEntityComponentImpl>();
				ENTITY_TEST_NOT_NULL(TEXT("Implementation"), Implementation);

				// A reduced LOD's pose: every slot allocated, the last bone not written
				const int32 CulledBoneIndex = NumBones - 1;
				TArray<FTransform> Pose;
				for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
				{
					Pose.Add(FTransform(FVector(BoneIndex + 1.0, 2.0, 3.0)));
				}
				TBitArray<> ValidBones(true, NumBones);
				ValidBones[CulledBoneIndex] = false;
				FSkinnedMeshTestUtils::SetCachedPose(*Mesh, Pose, ValidBones);

				FTransform Transform;
				ENTITY_TEST_TRUE(TEXT("A posed bone resolves"), Implementation->GetSocketTransform(RefSkeleton.GetBoneName(0), Transform, /*bWorldSpace*/ false));
				ENTITY_TEST_TRUE(TEXT("To its cached transform"), Transform.Equals(Pose[0]));
				ENTITY_TEST_FALSE(TEXT("A bone the pose does not hold does not resolve"), Implementation->GetSocketTransform(RefSkeleton.GetBoneName(CulledBoneIndex), Transform, /*bWorldSpace*/ false));
			});
		});

		Describe("ActorPose", [this]()
		{
			It("ReadsThePosePublishedFromAnActorSkeletalMesh", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeBareMesh();
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> Publisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The publisher installs on a bare mesh"), Publisher.IsValid() && Publisher->IsValid());
				ENTITY_TEST_TRUE(TEXT("The bare mesh renders from the publisher"), FActorPosePublisher::HasRenderOutput(Mesh));
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_TRUE(TEXT("The skinned implementation reads the published system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Mesh).IsValid());
			});

			It("ReadsNothingOnceThePublisherIsDestroyed", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Mesh = MakeBareMesh();
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> Publisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The publisher installs on a bare mesh"), Publisher.IsValid());
				Publisher.Reset();
				ENTITY_TEST_FALSE(TEXT("The binding is cleared"), FActorPosePublisher::HasRenderOutput(Mesh));
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_FALSE(TEXT("The skinned implementation reads no system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Mesh).IsValid());
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});

			It("RunsWithNoOutputOnceTheTargetImplementationIsDestroyed", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Mesh = MakeBareMesh();
				verse::entity* Entity = Entities.Last();
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> Publisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The publisher installs on a bare mesh"), Publisher.IsValid() && Publisher->IsValid());

				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
				Mesh->SetWantsImplementation(false);
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				ENTITY_TEST_FALSE(TEXT("The mesh has no skinned implementation"), FSkinnedMeshTestUtils::IsSkinned(*Mesh));
				ENTITY_TEST_FALSE(TEXT("The publisher is no longer valid"), Publisher->IsValid());

				// The system runs with its output unbound from the destroyed implementation.
				Publisher->RunInitialTickInEditor();
				Publisher.Reset();
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});

			It("ClearsTheActorSourceRenderTransformWhenAnotherPublisherTakesTheTarget", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeBareMesh();
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> ActorPublisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The actor publisher installs"), ActorPublisher.IsValid() && ActorPublisher->IsValid());
				ENTITY_TEST_TRUE(TEXT("The target renders at the source component"), Mesh->GetRenderTransformOverride().IsSet());

				TUniquePtr<FActorPosePublisher> Sourceless = FActorPosePublisher::TryCreate(Mesh);
				ENTITY_TEST_TRUE(TEXT("A sourceless publisher takes the target"), Sourceless.IsValid() && Sourceless->IsValid());
				ENTITY_TEST_FALSE(TEXT("The target no longer renders at the source component"), Mesh->GetRenderTransformOverride().IsSet());
				ActorPublisher.Reset();
				Sourceless.Reset();
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			});

			It("DrivesSeveralBarePartsFromOneActorSource", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Body = MakeBareMesh();
				verse::mesh_component* Part = MakeBareMesh();
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> BodyPublisher = FActorPosePublisher::TryCreate(SourceMesh, Body);
				TUniquePtr<FActorPosePublisher> PartPublisher = FActorPosePublisher::TryCreate(SourceMesh, Part);
				ENTITY_TEST_TRUE(TEXT("Body publisher installs"), BodyPublisher.IsValid() && BodyPublisher->IsValid());
				ENTITY_TEST_TRUE(TEXT("Part publisher installs"), PartPublisher.IsValid() && PartPublisher->IsValid());
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_TRUE(TEXT("Body reads a system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Body).IsValid());
				ENTITY_TEST_TRUE(TEXT("Part reads a system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Part).IsValid());
				ENTITY_TEST_FALSE(TEXT("Each part reads its own system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Body) == FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Part));
			});

			It("ChainsABarePartOffABareBody", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Body = MakeBareMesh();
				verse::mesh_component* Part = MakeBareMesh();
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> BodyPublisher = FActorPosePublisher::TryCreate(SourceMesh, Body);
				ENTITY_TEST_TRUE(TEXT("Body publisher installs"), BodyPublisher.IsValid());
				TUniquePtr<FActorPosePublisher> PartPublisher = FActorPosePublisher::TryCreate(Body, Part);
				ENTITY_TEST_TRUE(TEXT("Part chains off the published body"), PartPublisher.IsValid() && PartPublisher->IsValid());
				ENTITY_TEST_TRUE(TEXT("Part reads a system"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Part).IsValid());

				// Parts must be torn down before the body they chain off
				PartPublisher.Reset();
				BodyPublisher.Reset();
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});

			It("RendersTheSourcePoseNotTheReferencePose", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Mesh = MakeBareMesh();
				MakeDrivenSourceActor(FTransform(FRotator(0.0, 45.0, 0.0), FVector(0.0, 0.0, 50.0)));
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> Publisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The publisher installs on a bare mesh"), Publisher.IsValid() && Publisher->IsValid());
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

				FSkinnedMeshTestUtils::FRenderOutputPose Pose;
				ENTITY_TEST_FALSE(TEXT("No pose before the publisher runs"), FSkinnedMeshTestUtils::ReadRenderOutputPose(*Mesh, Pose));
				TickWorld(2);
				ENTITY_TEST_TRUE(TEXT("The publisher wrote a pose"), FSkinnedMeshTestUtils::ReadRenderOutputPose(*Mesh, Pose));
				ENTITY_TEST_TRUE(TEXT("The bare mesh renders the source pose, not the reference (T) pose"), DiffersFromReferencePose(Pose));
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});

			It("RendersTheReferencePoseFromAnUnposedSource", [this]()
			{
				// Control: an unposed source must give the reference pose
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeBareMesh();
				MakeDrivenSourceActor(FTransform::Identity);
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> Publisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The publisher installs on a bare mesh"), Publisher.IsValid() && Publisher->IsValid());
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

				FSkinnedMeshTestUtils::FRenderOutputPose Pose;
				TickWorld(2);
				ENTITY_TEST_TRUE(TEXT("The publisher wrote a pose"), FSkinnedMeshTestUtils::ReadRenderOutputPose(*Mesh, Pose));
				ENTITY_TEST_FALSE(TEXT("An unposed source gives the reference pose"), DiffersFromReferencePose(Pose));
			});

			It("RendersTheSourcePoseOnAPartChainedOffABareBody", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Body = MakeBareMesh();
				verse::mesh_component* Part = MakeBareMesh();
				MakeDrivenSourceActor(FTransform(FRotator(0.0, 45.0, 0.0), FVector(0.0, 0.0, 50.0)));
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> BodyPublisher = FActorPosePublisher::TryCreate(SourceMesh, Body);
				TUniquePtr<FActorPosePublisher> PartPublisher = FActorPosePublisher::TryCreate(Body, Part);
				ENTITY_TEST_TRUE(TEXT("Body publisher installs"), BodyPublisher.IsValid() && BodyPublisher->IsValid());
				ENTITY_TEST_TRUE(TEXT("Part publisher installs"), PartPublisher.IsValid() && PartPublisher->IsValid());

				FSkinnedMeshTestUtils::FRenderOutputPose Pose;
				TickWorld(3);
				ENTITY_TEST_TRUE(TEXT("The part's publisher wrote a pose"), FSkinnedMeshTestUtils::ReadRenderOutputPose(*Part, Pose));
				ENTITY_TEST_TRUE(TEXT("The part renders the source pose through the body, not the reference pose"), DiffersFromReferencePose(Pose));

				// Parts must be torn down before the body they chain off
				PartPublisher.Reset();
				BodyPublisher.Reset();
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});
		});

		Describe("FlagOnRegression", [this]()
		{
			It("KeepsItsModifierStack", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				FEnsureScope EnsureScope;
				verse::mesh_component* Mesh = MakeAnimatedMesh();
				ENTITY_TEST_TRUE(TEXT("test_skeletal_mesh_component implements has_skeletal_animation"), Mesh->GetClass()->ImplementsInterface(verse::has_skeletal_animation::StaticClass()));
				ENTITY_TEST_TRUE(TEXT("Skinned"), FSkinnedMeshTestUtils::IsSkinned(*Mesh));
				ENTITY_TEST_TRUE(TEXT("A modifier stack is bound"), FSkinnedMeshTestUtils::HasModifierStack(*Mesh));
				ENTITY_TEST_EQUAL(TEXT("No ensure fired"), 0, EnsureScope.GetCount());
			});

			It("ReadsThePublisherOverItsEmptyStack", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeAnimatedMesh();
				ENTITY_TEST_FALSE(TEXT("An empty stack has no render output"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Mesh).IsValid());
				MakeSourceActor();
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				TUniquePtr<FActorPosePublisher> Publisher = FActorPosePublisher::TryCreate(SourceMesh, Mesh);
				ENTITY_TEST_TRUE(TEXT("The publisher installs"), Publisher.IsValid());
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
				ENTITY_TEST_TRUE(TEXT("The publisher is read over the empty stack"), FSkinnedMeshTestUtils::GetRenderOutputSystemToRead(*Mesh).IsValid());
			});
		});

		Describe("WorldPositionOffset", [this]()
		{
			It("MirrorsWpoSettingsToSkinnedSceneProxyDesc", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				verse::mesh_component* Mesh = MakeBareMesh();
				ENTITY_TEST_TRUE(TEXT("Skinned"), FSkinnedMeshTestUtils::IsSkinned(*Mesh));

				bool bEvaluateWpo = false;
				int32 WpoDisableDistance = -1;
				ENTITY_TEST_TRUE(TEXT("Reads default skinned WPO desc"), FSkinnedMeshTestUtils::ReadWorldPositionOffsetProxyDesc(*Mesh, bEvaluateWpo, WpoDisableDistance));
				ENTITY_TEST_TRUE(TEXT("EvaluateWorldPositionOffset defaults to true"), bEvaluateWpo);
				ENTITY_TEST_EQUAL(TEXT("WorldPositionOffsetDisableDistance defaults to 0"), 0, WpoDisableDistance);

				Mesh->SetEvaluateWorldPositionOffset(false);
				Mesh->SetWorldPositionOffsetDisableDistanceInternal(Eaccessor{}, 1500);
				ENTITY_TEST_TRUE(TEXT("Reads updated skinned WPO desc"), FSkinnedMeshTestUtils::ReadWorldPositionOffsetProxyDesc(*Mesh, bEvaluateWpo, WpoDisableDistance));
				ENTITY_TEST_FALSE(TEXT("EvaluateWorldPositionOffset=false reaches skinned proxy desc"), bEvaluateWpo);
				ENTITY_TEST_EQUAL(TEXT("WorldPositionOffsetDisableDistance=1500 reaches skinned proxy desc"), 1500, WpoDisableDistance);

				Mesh->SetWorldPositionOffsetDisableDistanceInternal(Eaccessor{}, -25);
				ENTITY_TEST_TRUE(TEXT("Reads clamped skinned WPO desc"), FSkinnedMeshTestUtils::ReadWorldPositionOffsetProxyDesc(*Mesh, bEvaluateWpo, WpoDisableDistance));
				ENTITY_TEST_EQUAL(TEXT("Negative WPO disable distance clamps to 0 on skinned proxy desc"), 0, WpoDisableDistance);
			});
		});
	}
}

#endif
