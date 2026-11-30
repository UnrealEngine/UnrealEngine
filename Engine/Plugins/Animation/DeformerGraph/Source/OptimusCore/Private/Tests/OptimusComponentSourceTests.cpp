// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ComponentSources/OptimusSkinnedMeshComponentSource.h"
#include "Components/SkeletalMeshComponent.h"
#include "DataInterfaces/OptimusDataInterfaceAdvancedSkeleton.h"
#include "DataInterfaces/OptimusDataInterfaceSkinnedMeshRead.h"
#include "DataInterfaces/OptimusDataInterfaceSkinWeightsAsVertexMask.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "OptimusHelpers.h"
#include "Misc/ScopeExit.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneInterface.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkeletalRenderPublic.h"
#include "StateStream/StateStreamGameInterface.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusSkinnedMeshComponentSourceRenderLodTest, "System.Plugins.DeformerGraph.ComponentSource.SkinnedMeshUsesRenderLOD",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusSkinnedMeshComponentSourceRenderLodTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(SkeletalMesh);

	// Without a mesh object there is no render LOD, so the deformer keeps the predicted LOD instead of reporting LOD 0.
	const UOptimusSkinnedMeshComponentSource* ComponentSource = GetDefault<UOptimusSkinnedMeshComponentSource>();
	const int32 UnregisteredPredictedLOD = 2;
	Component->SetPredictedLODLevel(UnregisteredPredictedLOD);
	TestEqual(TEXT("An unregistered component deforms its predicted LOD"), ComponentSource->GetLodIndex(Component), UnregisteredPredictedLOD);

	Component->RegisterComponentWithWorld(World);
	ON_SCOPE_EXIT
	{
		Component->UnregisterComponent();
	};

	if (!TestNotNull(TEXT("The registered component has a mesh object"), Component->MeshObject))
	{
		return false;
	}

	// A predicted LOD past the mesh LODs is clamped to the last one when it is sent to the mesh object.
	const int32 NumLODs = SkeletalMesh->GetLODNum();
	Component->SetPredictedLODLevel(NumLODs);
	const int32 RenderLOD = Component->GetRenderLODIndex();
	TestEqual(TEXT("The render LOD is clamped to the last LOD"), RenderLOD, NumLODs - 1);
	TestEqual(TEXT("The deformer uses the render LOD"), ComponentSource->GetLodIndex(Component), RenderLOD);

	const FName VertexDomain = UOptimusSkinnedMeshComponentSource::Domains::Vertex;
	const Optimus::Expression::FParseResult VertexDomainParseResult = Optimus::ParseExecutionDomainExpression(VertexDomain.ToString(), ComponentSource);
	int32 EvaluatedLodIndex = INDEX_NONE;
	TArray<int32> EvaluatedCounts;
	if (!TestTrue(TEXT("The vertex domain evaluates"), Optimus::EvaluateExecutionDomainExpressionParseResult(VertexDomainParseResult, ComponentSource, Component, EvaluatedLodIndex, EvaluatedCounts)))
	{
		return false;
	}

	TArray<int32> RenderLODCounts;
	ComponentSource->GetComponentElementCountsForExecutionDomain(VertexDomain, Component, RenderLOD, RenderLODCounts);
	TestEqual(TEXT("The evaluation reports the render LOD"), EvaluatedLodIndex, RenderLOD);
	TestTrue(TEXT("The evaluated counts are the reported LOD's counts"), EvaluatedCounts == RenderLODCounts);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusSkinWeightsAsVertexMaskMissingProfileTest, "System.Plugins.DeformerGraph.SkinWeightsAsVertexMask.LODWithoutProfileUsesSkinWeights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusSkinWeightsAsVertexMaskMissingProfileTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(SkeletalMesh);
	Component->RegisterComponentWithWorld(World);
	ON_SCOPE_EXIT
	{
		Component->UnregisterComponent();
	};

	if (!TestNotNull(TEXT("The registered component has a mesh object"), Component->MeshObject))
	{
		return false;
	}

	const FName MissingProfile(TEXT("ProfileTheCubeDoesNotHave"));
	const int32 RenderLOD = Component->GetRenderLODIndex();
	const FSkeletalMeshLODRenderData& RenderLODData = Component->MeshObject->GetSkeletalMeshRenderData().LODRenderData[RenderLOD];
	if (!TestFalse(TEXT("The render LOD doesn't contain the profile"), RenderLODData.SkinWeightProfilesData.ContainsProfile(MissingProfile)))
	{
		return false;
	}

	UOptimusSkinWeightsAsVertexMaskDataProvider* Provider = NewObject<UOptimusSkinWeightsAsVertexMaskDataProvider>(GetTransientPackage(), NAME_None, RF_Transient);
	Provider->SkeletalMesh = Component;
	Provider->SkinWeightProfile = MissingProfile;

	TUniquePtr<FOptimusSkinWeightsAsVertexMaskDataProviderProxy> Proxy(static_cast<FOptimusSkinWeightsAsVertexMaskDataProviderProxy*>(Provider->GetRenderProxy()));
	TestNotNull(TEXT("The mask binds the component's scene"), Proxy->SceneInterface);
	TestEqual(TEXT("The mask has a bone selection for every LOD"), Proxy->BoneIsSelectedPerSectionPerLod.Num(), SkeletalMesh->GetLODNum());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusAdvancedSkeletonMissingProfileTest, "System.Plugins.DeformerGraph.AdvancedSkeleton.LODWithoutProfileUsesSkinWeights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusAdvancedSkeletonMissingProfileTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(SkeletalMesh);
	Component->RegisterComponentWithWorld(World);
	ON_SCOPE_EXIT
	{
		Component->UnregisterComponent();
	};

	if (!TestNotNull(TEXT("The registered component has a mesh object"), Component->MeshObject))
	{
		return false;
	}

	const FName MissingProfile(TEXT("ProfileTheCubeDoesNotHave"));
	const int32 RenderLOD = Component->GetRenderLODIndex();
	const FSkeletalMeshLODRenderData& RenderLODData = Component->MeshObject->GetSkeletalMeshRenderData().LODRenderData[RenderLOD];
	if (!TestFalse(TEXT("The render LOD doesn't contain the profile"), RenderLODData.SkinWeightProfilesData.ContainsProfile(MissingProfile)))
	{
		return false;
	}

	UOptimusAdvancedSkeletonDataInterface* DataInterface = NewObject<UOptimusAdvancedSkeletonDataInterface>(GetTransientPackage(), NAME_None, RF_Transient);
	DataInterface->SkinWeightProfile = MissingProfile;
	DataInterface->bEnableLayeredSkinning = false;

	UOptimusAdvancedSkeletonDataProvider* Provider = NewObject<UOptimusAdvancedSkeletonDataProvider>(GetTransientPackage(), NAME_None, RF_Transient);
	Provider->Init(DataInterface, Component);

	TUniquePtr<FOptimusAdvancedSkeletonDataProviderProxy> Proxy(static_cast<FOptimusAdvancedSkeletonDataProviderProxy*>(Provider->GetRenderProxy()));
	TestNotNull(TEXT("The skeleton binds the component's scene"), Proxy->SceneInterface);
	TestEqual(TEXT("The skeleton keeps the requested profile"), Proxy->SkinWeightProfile, MissingProfile);

	bool bHasFallbackWeights = false;
	FSkeletalMeshObject* MeshObject = Component->MeshObject;
	ENQUEUE_RENDER_COMMAND(OptimusMissingProfileWeights)([MeshObject, RenderLOD, &RenderLODData, MissingProfile, &bHasFallbackWeights](FRHICommandListImmediate&)
	{
		bHasFallbackWeights = Optimus::GetSkinWeightBufferInfo(*MeshObject, RenderLOD, RenderLODData, MissingProfile).InputWeightStreamSRV.IsValid();
	});
	FlushRenderingCommands();
	TestTrue(TEXT("The missing profile binds the LOD's regular skin weights"), bHasFallbackWeights);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusSkinnedMeshReadOnlyGraphTest, "System.Plugins.DeformerGraph.SkinnedMeshRead.ReadOnlyGraphKeepsVertexFactoryAccess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusSkinnedMeshReadOnlyGraphTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(SkeletalMesh);
	Component->RegisterComponentWithWorld(World);
	ON_SCOPE_EXIT
	{
		Component->UnregisterComponent();
	};

	if (!TestNotNull(TEXT("The registered component has a mesh object"), Component->MeshObject))
	{
		return false;
	}

	if (!TestFalse(TEXT("The mesh is skinned on the GPU, so it has deformed buffers"), Component->MeshObject->IsCPUSkinned()))
	{
		return false;
	}

	World->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();

	FSceneInterface* Scene = Component->GetScene();
	const uint64 ReadEveryInput = MAX_uint64;
	const bool bIsPrimaryComponent = true;
	FOptimusSkinnedMeshReadDataProviderProxy ReadProxy(Component->GetSkinnedMeshComponentInterface(), ReadEveryInput, bIsPrimaryComponent, NAME_None, FOptimusGraphInvocation());
	FSkeletalMeshObject* MeshObject = Component->MeshObject;
	bool bHasDeformedPositions = false;

	// A writer graph allocates the deformed positions; the next graph only reads them. RDG validation fails that graph
	// if the reader requests a different external access than the one the buffers are registered with.
	ENQUEUE_SCENE_UPDATE(OptimusSkinnedMeshReadOnlyGraph, Scene)([Scene, MeshObject, &ReadProxy, &bHasDeformedPositions](FRHICommandListImmediate& RHICmdList)
	{
		Scene->UpdateAllPrimitiveSceneInfos(RHICmdList);
		const int32 LodIndex = MeshObject->GetLOD();

		{
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGExternalAccessQueue ExternalAccessQueue;
			FSkeletalMeshDeformerHelpers::AllocateVertexFactoryPositionBuffer(GraphBuilder, ExternalAccessQueue, MeshObject, LodIndex, TEXT("OptimusTest.DeformedPosition"));
			ExternalAccessQueue.Submit(GraphBuilder);
			GraphBuilder.Execute();
		}

		FRDGBuilder GraphBuilder(RHICmdList);
		FRDGExternalAccessQueue ExternalAccessQueue;
		bHasDeformedPositions = FSkeletalMeshDeformerHelpers::GetAllocatedPositionBuffer(GraphBuilder, MeshObject, LodIndex) != nullptr;
		const FComputeDataProviderRenderProxy::FAllocationData AllocationData{1, ExternalAccessQueue};
		ReadProxy.AllocateResources(GraphBuilder, AllocationData);
		ExternalAccessQueue.Submit(GraphBuilder);
		GraphBuilder.Execute();
	});
	FlushRenderingCommands();

	TestTrue(TEXT("The read-only graph has deformed positions to read"), bHasDeformedPositions);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
