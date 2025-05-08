// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component/SkinnedMeshComponentExtensions.h"
#include "GenerationTools.h"
#include "Components/SkinnedMeshComponent.h"
#include "Animation/AnimTrace.h"
#include "Module/AnimNextModuleInstance.h"

namespace UE::Anim::Private
{
	// When enabled, we mark the component render data as being dirty on the main thread and we'll send the data
	// to the render thread at the end of the frame, same as AnimBP
	// When disabled, we do it inline here
	static bool GUseDeferredRenderDataUpdate = true;
	FAutoConsoleVariableRef CVar_UseDeferredRenderDataUpdate(TEXT("a.AnimNext.UseDeferredRenderDataUpdate"), GUseDeferredRenderDataUpdate, TEXT("Whether or not to defer the render data update to the end of frame"));
}

namespace UE::Anim
{

void FSkinnedMeshComponentExtensions::CompleteAndDispatch(
	USkinnedMeshComponent* InComponent,
	TConstArrayView<FBoneIndexType> InParentIndices,
	TConstArrayView<FBoneIndexType> InRequiredBoneIndices,
	TConstArrayView<FTransform> InLocalSpaceTransforms,
	TUniqueFunction<void(USkinnedMeshComponent*)>&& InGameThreadCallback)
{
	bool bNeedsChildTransformUpdate = false;

	// Fill the component space transform buffer
	TArrayView<FTransform> ComponentSpaceTransforms = InComponent->GetEditableComponentSpaceTransforms();
	if (ComponentSpaceTransforms.Num() > 0)
	{
		UE::AnimNext::FGenerationTools::ConvertLocalSpaceToComponentSpace(InParentIndices, InLocalSpaceTransforms, InRequiredBoneIndices, ComponentSpaceTransforms);

		// Flag buffer for flip
		InComponent->bNeedToFlipSpaceBaseBuffers = true;

		InComponent->FlipEditableSpaceBases();
		InComponent->bHasValidBoneTransform = true;

		InComponent->InvalidateCachedBounds();
		InComponent->UpdateBounds();

		if (!UE::Anim::Private::GUseDeferredRenderDataUpdate)
		{
			// Send updated transforms & bounds to the renderer
			InComponent->SendRenderDynamicData_Concurrent();
			InComponent->SendRenderTransform_Concurrent();
		}

		bNeedsChildTransformUpdate = InComponent->bHasSocketAttachments;

		if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
		{
			TRACE_SKELETAL_MESH_COMPONENT(SkeletalMeshComponent);
		}
	}

	if (bNeedsChildTransformUpdate || InGameThreadCallback || UE::Anim::Private::GUseDeferredRenderDataUpdate)
	{
		FAnimNextModuleInstance::RunTaskOnGameThread(
			[
				WeakComponent = TWeakObjectPtr<USkinnedMeshComponent>(InComponent),
				bNeedsChildTransformUpdate,
				GameThreadCallback = MoveTemp(InGameThreadCallback)
			]()
			{
				USkinnedMeshComponent* Component = WeakComponent.Get();
				if (Component == nullptr)
				{
					return;
				}

				SCOPED_NAMED_EVENT(AnimNext_SkinnedMesh_CompleteAndDispatch_GameThread, FColor::Orange);
				if (bNeedsChildTransformUpdate)
				{
					Component->UpdateChildTransforms(EUpdateTransformFlags::OnlyUpdateIfUsingSocket);
				}

				if (GameThreadCallback)
				{
					GameThreadCallback(Component);
				}

				if (UE::Anim::Private::GUseDeferredRenderDataUpdate)
				{
					// Need to send new bounds to the render thread
					Component->MarkRenderTransformDirty();

					// New bone positions need to be sent to render thread
					Component->MarkRenderDynamicDataDirty();
				}
			});
	}
}

}
