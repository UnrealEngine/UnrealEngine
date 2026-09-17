// Copyright Epic Games, Inc. All Rights Reserved.

#include "Workspace/LayerStackViewportController.h"

#include "AdvancedPreviewScene.h"
#include "UAFLayerStack.h"
#include "UAFLayerStack_EditorData.h"
#include "UncookedOnlyUtils.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "Component/AnimNextComponent.h"
#include "Engine/PreviewMeshCollection.h"
#include "Module/UAFSystemAssetData.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/UAFAssetData.h"
#include "UAF/UAFAssetFactory.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/Viewport/ViewportSceneDescription.h"

namespace UE::UAF::LayeringEditor
{
	void FLayerStackViewportController::OnEnter(const FViewportContext& InViewportContext)
	{
		UUAFLayerStack* LayerStack = Cast<UUAFLayerStack>(InViewportContext.OutlinerObject);
		if (!LayerStack)
		{
			UE_LOGFMT(LogAnimation, Warning, "Workspace Preview: OutlinerObject was null or not of the expected type: {ExpectedType}", GetNameSafe(UUAFLayerStack::StaticClass()));
			return;
		}

		const UUAFLayerStack_EditorData* LayerStackEditorData = UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack);
		if (!LayerStackEditorData)
		{
			UE_LOGF(LogAnimation, Warning, "Workspace Preview:  Could not get valid editor data for the provided layer stack ");
			return;
		}

		// Check which host we need to run on the preview, prefer AnimNode when both are set.
		const bool bRunAsAnimNode = LayerStackEditorData->ShouldCreateAnimNodeData();

		FSystemAssetHandle SystemAssetHandle;
		const UUAFSystem* GraphVariableSystem = nullptr;
		if (bRunAsAnimNode)
		{
			TInstancedStruct<FUAFAnimNodeDesc> LayerStackDesc;
			LayerStackDesc.InitializeAs<Layering::FUAFLayerStackNodeDesc>().LayerStack = LayerStack;

			const FUAFAnimNodeDescEx AnimNode = FUAFAnimNodeDescEx::Make(LayerStackDesc, {});
			if (!AnimNode.IsValid())
			{
				UE_LOGFMT(LogAnimation, Warning, "Workspace Preview: Failed to build an anim node to run {LayerStack}", GetNameSafe(LayerStack));
				return;
			}

			SystemAssetHandle.InitializeAs<FUAFSystemFactoryAsset_AnimNode>(AnimNode);
		}
		else
		{
			GraphVariableSystem = LoadObject<UUAFSystem>(GetTransientPackage(), TEXT("/UAFAnimGraph/Internal/S_SingleGraph.S_SingleGraph"));
			if (!GraphVariableSystem)
			{
				UE_LOGFMT(LogAnimation, Warning, "Workspace Preview: Failed to load a UAF system to run {LayerStack}", GetNameSafe(LayerStack));
				return;
			}

			SystemAssetHandle = FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFSystemFactoryAsset>(GraphVariableSystem);
		}

		if (const UUAFViewportSceneDescription* UAFViewportSceneDescription = Cast<UUAFViewportSceneDescription>(InViewportContext.SceneDescription))
		{
			// Add main mesh to the scene
			if (UAFViewportSceneDescription->SkeletalMesh)
			{
				AddMeshToPreview(InViewportContext.PreviewScene, SystemAssetHandle, GraphVariableSystem, LayerStack, UAFViewportSceneDescription->SkeletalMesh);
			}

			// Add any additional meshes to the scene
			if (UAFViewportSceneDescription->AdditionalMeshes)
			{
				for (int32 MeshIndex = 0; MeshIndex < UAFViewportSceneDescription->AdditionalMeshes->SkeletalMeshes.Num(); ++MeshIndex)
				{
					const TSoftObjectPtr<USkeletalMesh> SkelMeshSoftPtr = UAFViewportSceneDescription->AdditionalMeshes->SkeletalMeshes[MeshIndex].SkeletalMesh;
				
					if (!SkelMeshSoftPtr.IsNull())
					{
						if (USkeletalMesh* SkeletalMesh = SkelMeshSoftPtr.LoadSynchronous())
						{
							AddMeshToPreview(InViewportContext.PreviewScene, SystemAssetHandle, GraphVariableSystem, LayerStack, SkeletalMesh);
						}
					}
				}
			}
		}
	}

	void FLayerStackViewportController::AddMeshToPreview(FAdvancedPreviewScene* PreviewScene, FSystemAssetHandle InSystemAssetHandle, const UUAFSystem* InGraphVariableSystem, UUAFLayerStack* LayerStack, USkeletalMesh* InSkeletalMesh)
	{
		if (!PreviewScene || !InSkeletalMesh || !InSystemAssetHandle.IsValid() || !LayerStack)
		{
			return;
		}
		
		if (const TObjectPtr<UWorld> PreviewWorld = PreviewScene->GetWorld())
		{
			if (AActor* PreviewActor = PreviewWorld->SpawnActor<AActor>(AActor::StaticClass()))
			{
				PreviewActors.Add(PreviewActor);
				
				// Create SkeletalMeshComponent for actor
				if (USkeletalMeshComponent* SkeletalMeshComponent = NewObject<USkeletalMeshComponent>(PreviewActor))
				{
					SkeletalMeshComponent->SetEnableAnimation(false);
					PreviewScene->AddComponent(SkeletalMeshComponent, FTransform::Identity);
					
					PreviewActor->SetRootComponent(SkeletalMeshComponent);
					SkeletalMeshComponent->SetSkeletalMesh(InSkeletalMesh);
				}
				else
				{
					UE_LOGF(LogAnimation, Warning, "Workspace Preview: Failed to create a valid SkeletalMeshComponent");
				}

				// Create UAFComponent for actor.
				if (UUAFComponent* UAFComponent = NewObject<UUAFComponent>(PreviewActor))
				{
					PreviewActor->AddInstanceComponent(UAFComponent);

					// SetAsset consumes the handle, so hand each component its own copy.
					UAFComponent->SetAsset(MoveTemp(InSystemAssetHandle));
					UAFComponent->RegisterComponent();
					UAFComponent->InitializeComponent();

					// If InGraphVariableSystem is set, it means we need to set the graph variable for the trait preview flavor.
					if (InGraphVariableSystem != nullptr)
					{
						if (!UAFComponent->SetVariable<TObjectPtr<UUAFAnimGraph>>(FUAFInputVariableReference::FromName("Graph", InGraphVariableSystem), LayerStack))
						{
							UE_LOGF(LogAnimation, Warning, "Workspace Preview: Could not set %ls as the graph asset in %ls", *GetNameSafe(LayerStack), *GetNameSafe(InGraphVariableSystem));
						}
					}
				}
				else
				{
					UE_LOGF(LogAnimation, Warning, "Workspace Preview: Failed to create a valid UAFComponent");
				}
			}
			else
			{
				UE_LOGF(LogAnimation, Warning, "Workspace Preview: Failed to spawn preview actor");
			}
		}
	}
	
	void FLayerStackViewportController::OnExit(FAdvancedPreviewScene* PreviewScene)
	{
		for (AActor* PreviewActor : PreviewActors)
		{
			if (PreviewActor)
			{
				if (PreviewScene && PreviewActor->GetRootComponent())
				{
					PreviewScene->RemoveComponent(PreviewActor->GetRootComponent());
				}
			
				PreviewActor->Destroy();
				PreviewActor = nullptr;
			}
		}
		
		PreviewActors.Empty();
	}
}
