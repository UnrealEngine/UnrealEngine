// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimTree/AnimTreeViewportController.h"

#include "AdvancedPreviewScene.h"
#include "EngineLogs.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/PreviewMeshCollection.h"
#include "Engine/SkeletalMesh.h"
#include "Logging/StructuredLog.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/Viewport/ViewportSceneDescription.h"

namespace UE::UAF::AnimNodeEditor
{
	void FAnimTreeViewportController::OnEnter(const FViewportContext& InViewportContext)
	{
		UUAFAnimTree* AnimTree = Cast<UUAFAnimTree>(InViewportContext.OutlinerObject);
		if (!AnimTree)
		{
			return;
		}

		TInstancedStruct<FUAFAnimNodeDesc> AnimTreeDesc;
		AnimTreeDesc.InitializeAs<FUAFAnimTreeNodeDesc>().AnimTree = AnimTree;

		const FUAFAnimNodeDescEx AnimNode = FUAFAnimNodeDescEx::Make(AnimTreeDesc, {});
		if (!AnimNode.IsValid())
		{
			return;
		}

		FSystemAssetHandle SystemAssetHandle;
		SystemAssetHandle.InitializeAs<FUAFSystemFactoryAsset_AnimNode>(AnimNode);

		if (const UUAFViewportSceneDescription* UAFViewportSceneDescription = Cast<UUAFViewportSceneDescription>(InViewportContext.SceneDescription))
		{
			if (UAFViewportSceneDescription->SkeletalMesh)
			{
				AddMeshToPreview(InViewportContext.PreviewScene, SystemAssetHandle, UAFViewportSceneDescription->SkeletalMesh);
			}

			if (UAFViewportSceneDescription->AdditionalMeshes)
			{
				for (int32 MeshIndex = 0; MeshIndex < UAFViewportSceneDescription->AdditionalMeshes->SkeletalMeshes.Num(); ++MeshIndex)
				{
					const TSoftObjectPtr<USkeletalMesh> SkelMeshSoftPtr = UAFViewportSceneDescription->AdditionalMeshes->SkeletalMeshes[MeshIndex].SkeletalMesh;

					if (!SkelMeshSoftPtr.IsNull())
					{
						if (USkeletalMesh* SkeletalMesh = SkelMeshSoftPtr.LoadSynchronous())
						{
							AddMeshToPreview(InViewportContext.PreviewScene, SystemAssetHandle, SkeletalMesh);
						}
					}
				}
			}
		}
	}

	void FAnimTreeViewportController::AddMeshToPreview(FAdvancedPreviewScene* PreviewScene, FSystemAssetHandle InSystemAssetHandle, USkeletalMesh* InSkeletalMesh)
	{
		if (!PreviewScene || !InSkeletalMesh || !InSystemAssetHandle.IsValid())
		{
			return;
		}

		const TObjectPtr<UWorld> PreviewWorld = PreviewScene->GetWorld();
		if (!PreviewWorld)
		{
			return;
		}

		AActor* PreviewActor = PreviewWorld->SpawnActor<AActor>(AActor::StaticClass());
		if (!PreviewActor)
		{
			return;
		}

		PreviewActors.Add(PreviewActor);

		if (USkeletalMeshComponent* SkeletalMeshComponent = NewObject<USkeletalMeshComponent>(PreviewActor))
		{
			SkeletalMeshComponent->SetEnableAnimation(false);
			PreviewScene->AddComponent(SkeletalMeshComponent, FTransform::Identity);

			PreviewActor->SetRootComponent(SkeletalMeshComponent);
			SkeletalMeshComponent->SetSkeletalMesh(InSkeletalMesh);
		}

		if (UUAFComponent* UAFComponent = NewObject<UUAFComponent>(PreviewActor))
		{
			PreviewActor->AddInstanceComponent(UAFComponent);

			UAFComponent->SetAsset(MoveTemp(InSystemAssetHandle));
			UAFComponent->RegisterComponent();
			UAFComponent->InitializeComponent();
		}
	}

	void FAnimTreeViewportController::OnExit(FAdvancedPreviewScene* PreviewScene)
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
			}
		}

		PreviewActors.Empty();
	}
}
