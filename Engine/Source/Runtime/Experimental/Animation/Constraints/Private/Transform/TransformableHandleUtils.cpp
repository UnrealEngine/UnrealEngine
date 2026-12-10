// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Transform/TransformableHandleUtils.h"

#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"

namespace TransformableHandleUtils
{
	
void MarkComponentForEvaluation(const USceneComponent* InSceneComponent, const bool bRecursive)
{
	if (InSceneComponent)
	{
		if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InSceneComponent))
		{
			UE::Anim::FAnimationEvaluationCache::Get().MarkForEvaluation(SkeletalMeshComponent);
		}
		
		if (bRecursive)
		{
			USceneComponent* Parent = InSceneComponent->GetAttachParent();
			while (Parent)
			{
				MarkComponentForEvaluation(Parent);
				Parent = Parent->GetAttachParent();
			}
		}
	}
}

void MarkParentForEvaluation(const UTransformableHandle* InParentHandle)
{
	if (!IsValid(InParentHandle) || !InParentHandle->IsValid())
	{
		return;
	}

	const USceneComponent* ParentComponent = Cast<USceneComponent>(InParentHandle->GetTarget().Get());
	if (!ParentComponent)
	{
		return;
	}

	constexpr bool bRecursive = true;
	if (InParentHandle->IsA<UTransformableComponentHandle>())
	{
		MarkComponentForEvaluation(ParentComponent, bRecursive);
	}
	else
	{
		MarkComponentForEvaluation(ParentComponent->GetAttachParent(), bRecursive);
	}
}

FTransform GetGlobalTransform(USceneComponent* InSceneComponent, const FName InSocketName)
{
	return EvaluateGlobalTransform(InSceneComponent, InSocketName);
}
	
FTransform EvaluateGlobalTransform(USceneComponent* InSceneComponent, const FName InSocketName)
{
	if (!InSceneComponent)
	{
		return FTransform::Identity;
	}

	constexpr bool bValidForTransforms = true;
	const TSharedRef<const UE::Anim::FAnimationEvaluator> AnimationEvaluator = EvaluateComponent(InSceneComponent);
	if (AnimationEvaluator->IsValid(bValidForTransforms))
	{
		return AnimationEvaluator->GetGlobalTransform(InSocketName);
	}

	if (!InSceneComponent->GetAttachParent())
	{
		return InSceneComponent->GetSocketTransform(InSocketName);
	}
	
	const bool bHasSkeletalMeshInHierarchy = [](const USceneComponent* Component)
	{
		while (Component)
		{
			if (Component->IsA<USkeletalMeshComponent>())
			{
				return true;
			}
			Component = Component->GetAttachParent();
		}
		return false;
	}(InSceneComponent);

	if (!bHasSkeletalMeshInHierarchy)
	{
		return InSceneComponent->GetSocketTransform(InSocketName);
	}

	FTransform Global = InSceneComponent->GetSocketTransform(InSocketName, RTS_Component) * InSceneComponent->GetRelativeTransform();

	USceneComponent* Parent = InSceneComponent->GetAttachParent();
	FName AttachSocket = InSceneComponent->GetAttachSocketName();
	while (Parent)
	{
		USkeletalMeshComponent* ParentSkeletalMeshComponent = Cast<USkeletalMeshComponent>(Parent);

		bool bFromEvaluator = false;
		if (ParentSkeletalMeshComponent && AttachSocket != NAME_None)
		{
			const TSharedRef<const UE::Anim::FAnimationEvaluator> ParentEvaluator = EvaluateComponent(ParentSkeletalMeshComponent);
			if (ParentEvaluator->IsValid(bValidForTransforms))
			{
				Global = Global * ParentEvaluator->GetRelativeTransform(AttachSocket);
				bFromEvaluator = true;
			}
		}

		if (!bFromEvaluator)
		{
			FTransform Socket = Parent->GetSocketTransform(AttachSocket, RTS_Component) * Parent->GetRelativeTransform();
			Global = Global * Socket;
		}

		AttachSocket = Parent->GetAttachSocketName();
		Parent = Parent->GetAttachParent();
	}

	return Global;
}

FTransform GetGlobalTransform(const USceneComponent* InSceneComponent, const FName InSocketName)
{
	using namespace UE::Anim;
	
	if (!InSceneComponent)
	{
		return FTransform::Identity;
	}

	const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InSceneComponent);	
	
	constexpr bool bValidForTransforms = true;
	FAnimationEvaluationCache& EvaluationCache = FAnimationEvaluationCache::Get();
	const TSharedRef<const FAnimationEvaluator> Evaluator = EvaluationCache.FindEvaluator(SkeletalMeshComponent);
	if (SkeletalMeshComponent && !Evaluator->IsValid(bValidForTransforms))
	{
		return InSceneComponent->GetSocketTransform(InSocketName);
	}
	
	const bool bShouldUseEvaluators = [&EvaluationCache, InSceneComponent]()
	{
		bool bUseEvaluators = false;
		
		const USceneComponent* Parent = InSceneComponent->GetAttachParent();
		FName AttachSocket = InSceneComponent->GetAttachSocketName();
		
		while (Parent)
		{
			const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Parent);
			if (SkeletalMeshComponent && AttachSocket != NAME_None)
			{
				constexpr bool bValidForTransforms = true;
				const TSharedRef<const FAnimationEvaluator> Evaluator = EvaluationCache.FindEvaluator(SkeletalMeshComponent);
				bUseEvaluators |= Evaluator->IsValid(bValidForTransforms);
				if (!bUseEvaluators)
				{
					return false;
				}
			}
			
			AttachSocket = Parent->GetAttachSocketName();
			Parent = Parent->GetAttachParent();
		}
			
		return bUseEvaluators;
	}();

	if (!bShouldUseEvaluators)
	{
		return InSceneComponent->GetSocketTransform(InSocketName);
	}

	FTransform Global = SkeletalMeshComponent && Evaluator->IsValid(bValidForTransforms) ?
		Evaluator->GetRelativeTransform(InSocketName) :
		InSceneComponent->GetSocketTransform(InSocketName, RTS_Component) * InSceneComponent->GetRelativeTransform();
	
	const USceneComponent* Parent = InSceneComponent->GetAttachParent();
	FName AttachSocket = InSceneComponent->GetAttachSocketName();
	while (Parent)
	{
		const USkeletalMeshComponent* ParentSkeletalMeshComponent = Cast<USkeletalMeshComponent>(Parent);

		bool bFromEvaluator = false;
		if (ParentSkeletalMeshComponent && AttachSocket != NAME_None)
		{
			const TSharedRef<const FAnimationEvaluator> ParentEvaluator = EvaluationCache.FindEvaluator(ParentSkeletalMeshComponent);
			if (!ParentEvaluator->IsValid(bValidForTransforms))
			{
				return InSceneComponent->GetSocketTransform(InSocketName);
			}
			Global = Global * ParentEvaluator->GetRelativeTransform(AttachSocket);
			bFromEvaluator = true;
		}

		if (!bFromEvaluator)
		{
			FTransform Socket = Parent->GetSocketTransform(AttachSocket, RTS_Component) * Parent->GetRelativeTransform();
			Global = Global * Socket;
		}

		AttachSocket = Parent->GetAttachSocketName();
		Parent = Parent->GetAttachParent();
	}

	return Global;
}

TSharedRef<const UE::Anim::FAnimationEvaluator> EvaluateComponent(USceneComponent* InSceneComponent)
{
	if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InSceneComponent))
	{
		return UE::Anim::FAnimationEvaluationCache::Get().GetEvaluator(SkeletalMeshComponent);
	}

	return UE::Anim::FAnimationEvaluator::GetInvalid();
}

TSharedRef<const UE::Anim::FAnimationEvaluator> EvaluateComponent(USceneComponent* InSceneComponent, const UE::Anim::FAnimationEvaluationTask& InTask)
{
	if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InSceneComponent))
	{
		return UE::Anim::FAnimationEvaluationCache::Get().GetEvaluator(SkeletalMeshComponent, InTask);
	}

	return UE::Anim::FAnimationEvaluator::GetInvalid();
}

}