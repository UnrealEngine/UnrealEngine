// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityControlRigImpl.h"

#include "AnimSequence/EntityAnimationSequenceImpl.h"
#include "EntitySkeletalAnimation.h"
#include "Factory/AnimGraphFactory.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "Assets/AssetTypes.h"
#include "ControlRigTrait.h"
#include "Graph/WeakAnimGraphReference.h"
#include "Mass/MassUtils.h"
#include "EntityModifiersUtils.h"
#include "Mass/EntityTimerFragment.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFWeakSystemReference.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"

FTopLevelAssetPath UEntityControlRigBlueprintImpl::GetClassKeyType() const
{
	return verse::control_rig_blueprint::StaticClass()->GetClassPathName();
}

FTopLevelAssetPath UEntityControlRigRuntimeAssetImpl::GetClassKeyType() const
{
	return verse::control_rig::StaticClass()->GetClassPathName();
}

void UEntityControlRigBaseImpl::OnSkeletonModifierBindToWorld(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	UE_LOG(LogEntitySkeletalAnimation, Verbose, TEXT("%s: UEntityControlRigBaseImpl::OnSkeletonModifierBindToWorld: Creating Mass entity."), *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	FEntityTimerFragment TimerFragment(SkeletalAnimation);
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(), { FConstStructView::Make(TimerFragment) }));
}

void UEntityControlRigBaseImpl::OnSkeletonModifierUnbindFromWorld(TInterfaceInstance<verse::modifier> InModifier) const
{
	UE_LOG(LogEntitySkeletalAnimation, Verbose, TEXT("%s: UEntityControlRigBaseImpl::OnSkeletonUnbindFromWorld: Destroying Mass entity."), *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(SkeletalAnimation, SkeletalAnimation->GetMassEntityHandle());
	SkeletalAnimation->SetMassEntityHandle(FMassEntityHandle());
}

void UEntityControlRigBaseImpl::OnSkeletonModifierAdded(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	
	// Skip creating UAF graph if we are not observable
	if (!verse::SkeletalAnimation::IsOutputObservable(InModifierStack))
	{
		return;
	}

	FUAFGraphFactoryAsset_EntityControlRig Asset(SkeletalAnimation);
	FAnimNextFactoryParams FactoryParams = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(Asset);

	const UUAFAnimGraph* UAFAnimGraph = UE::UAF::FAnimGraphFactory::GetOrBuildGraph(Asset, FactoryParams);
	if (ensure(UAFAnimGraph))
	{
		UEntitySkeletonModifierStackImpl* StackImpl = InModifierStack->GetImplChecked<UEntitySkeletonModifierStackImpl>();
		SkeletalAnimation->GraphReference = UE::UAF::FAnimGraphReference(UAFAnimGraph, StackImpl->GetSystemReference(), MoveTemp(FactoryParams));
	}
}

void UEntityControlRigBaseImpl::OnSkeletonModifierRemoved(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	SkeletalAnimation->GraphReference.Reset();
}

UE::UAF::FWeakAnimGraphReference UEntityControlRigBaseImpl::GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	return UE::UAF::FWeakAnimGraphReference(SkeletalAnimation->GraphReference);
}

TOptional<double> UEntityControlRigBaseImpl::GetLifetime(TInterfaceInstance<verse::modifier> InModifier) const
{
	return TOptional<double>(std::numeric_limits<double>::infinity());
}

void UEntityControlRigBaseImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& InVerseValue) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
	UObject* AssetObject = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;
	if (!AssetObject)
	{
		return;
	}

	// FVerseValue is not safe to copy and access in a worker thread so we extract the value on the main thread first.
	TVariant<double, bool, int64, FVector, FRotator, FTransform> Value;
	if (InVerseValue.Is<double>())
	{
		Value.Set<double>(InVerseValue.AsChecked<double>());
	}
	else if (InVerseValue.Is<bool>())
	{
		Value.Set<bool>(InVerseValue.AsChecked<bool>());
	}
	else if (InVerseValue.Is<int64>())
	{
		Value.Set<int64>(InVerseValue.AsChecked<int64>());
	}
	else if (InVerseValue.Is<FVVector3>())
	{
		Value.Set<FVector>(VerseSpatialMath::ToFVector(InVerseValue.AsChecked<FVVector3>()));
	}
	else if (InVerseValue.Is<FVRotation>())
	{
		Value.Set<FRotator>(InVerseValue.AsChecked<FVRotation>().Quaternion.Rotator());
	}
	else if (InVerseValue.Is<FVTransform>())
	{
		const FVTransform VerseTransform = InVerseValue.AsChecked<FVTransform>();

		const FVector UETranslationVector = VerseSpatialMath::ToFVector(VerseTransform.Translation);
		const FQuat UERotationQuat(VerseTransform.Rotation.Quaternion);
		const FVector UEScaleVector = VerseSpatialMath::ToFVector(VerseTransform.Scale);
		const FTransform UETransform(UERotationQuat, UETranslationVector, UEScaleVector);

		Value.Set<FTransform>(UETransform);
	}
	else
	{
		return;
	}

	SkeletalAnimation->GraphReference.QueueTask([PropertyName, Value, AssetObject](const UE::UAF::FInstanceTaskContext& InContext)
	{
		FAnimNextGraphInstance* GraphInstance = InContext.GetAssetInstance().AsPtr<FAnimNextGraphInstance>();
		if (!GraphInstance)
		{
			return;
		}

		const FAnimNextVariableReference VarRef = FAnimNextVariableReference::FromName(FName(PropertyName), AssetObject);

		if (Value.IsType<double>())
		{
			GraphInstance->SetVariable(VarRef, Value.Get<double>());
		}
		else if (Value.IsType<bool>())
		{
			GraphInstance->SetVariable(VarRef, Value.Get<bool>());
		}
		else if (Value.IsType<int64>())
		{
			GraphInstance->SetVariable(VarRef, Value.Get<int64>());
		}
		else if (Value.IsType<FVector>())
		{
			GraphInstance->SetVariable(VarRef, Value.Get<FVector>());
		}
		else if (Value.IsType<FRotator>())
		{
			GraphInstance->SetVariable(VarRef, Value.Get<FRotator>());
		}
		else if (Value.IsType<FTransform>())
		{
			GraphInstance->SetVariable(VarRef, Value.Get<FTransform>());
		}
	});
}