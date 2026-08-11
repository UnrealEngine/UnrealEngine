// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityControlRigImpl.h"

#include "EntitySkeletalAnimation.h"
#include "VerseModifierStack.h"
#include "Assets/AssetTypes.h"
#include "ControlRigTrait.h"
#include "Mass/MassUtils.h"
#include "EntityModifiersUtils.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/EntityModifierRelevancyFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Module/UAFWeakSystemReference.h"
#include "Param/ParamType.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "ControlRigBlueprintGeneratedClass.h"
#include "ControlRigRuntimeAsset.h"
#include "EntitySkeleton.h"
#include "Math/NumericLimits.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFControlRigNode.h"
#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"
#include "UAFControlRigAssetData.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"

UClass* UEntityControlRigBlueprintImpl::GetImplType() const
{
	return verse::control_rig_blueprint::StaticClass();
}

UClass* UEntityControlRigRuntimeAssetImpl::GetImplType() const
{
	return verse::control_rig::StaticClass();
}

TNotNull<UClass*> UEntityControlRigBaseImpl::GetModifierType() const
{
	return verse::modifier::StaticClass();
}

TNotNull<UStruct*> UEntityControlRigBaseImpl::GetValueType() const
{
	return verse::skeleton::StaticClass();
}

void UEntityControlRigBaseImpl::OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const
{
	UEntitySkeletonModifierStackImpl* StackImpl = Cast<UEntitySkeletonModifierStackImpl>(InTarget);
	FMeshEntityComponentImpl_Skinned* MeshImpl = StackImpl ? StackImpl->GetMeshImpl() : nullptr;
	if (MeshImpl)
	{
		EnsureUAFDataPresent(InModifier, MeshImpl);
	}
}

void UEntityControlRigBaseImpl::OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityControlRigBaseImpl::OnModifierCreate: Creating Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	TArray<FConstStructView, TInlineAllocator<3>> Fragments;
	FEntityTimerFragment TimerFragment(SkeletalAnimation, std::numeric_limits<double>::infinity());
	Fragments.Add(FConstStructView::Make(TimerFragment));
	FEntitySkeletonModifierSystemFragment SystemFragment;
	Fragments.Add(FConstStructView::Make(SystemFragment));
	FEntityModifierRelevancyFragment RelevancyFragment(SkeletalAnimation);
	Fragments.Add(FConstStructView::Make(RelevancyFragment));
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(), Fragments));
}

void UEntityControlRigBaseImpl::OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{
	using namespace verse::Modifiers;
	
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityControlRigBaseImpl::OnModifierDestroy: Destroying UAF graph.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));

	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(SkeletalAnimation, SkeletalAnimation->GetMassEntityHandle());
	SkeletalAnimation->SetMassEntityHandle(FMassEntityHandle());
}

void UEntityControlRigBaseImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;
	
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	FEntitySkeletonModifierSystemFragment* SystemFragmentPtr = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(InModifier);
	if (ensure(SystemFragmentPtr))
	{
		if (SystemFragmentPtr->IsValid())
		{
			return;
		}

		const TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
		UObject* Object = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;
		FControlRigAssetStrongReference ControlRigReference;
		if (UControlRigBlueprintGeneratedClass* ControlRigClass = Cast<UControlRigBlueprintGeneratedClass>(Object))
		{
			ControlRigReference.Set(ControlRigClass);
		}
		else if (UControlRigRuntimeAsset* ControlRigRuntimeAsset = Cast<UControlRigRuntimeAsset>(Object))
		{
			ControlRigReference.Set(ControlRigRuntimeAsset);
		}

		// Build a control-rig anim node, feeding it the stack's input pose so the rig operates on the pose beneath it.
		TInstancedStruct<FUAFAnimNodeDesc> BaseNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFControlRigDesc>();
		FUAFControlRigDesc& ControlRigDesc = BaseNode.GetMutable<FUAFControlRigDesc>();
		ControlRigDesc.SetControlRigReference(ControlRigReference);
		TInstancedStruct<FUAFAnimNodeDesc> InputNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFUseExternalPoseNodeDesc>();
		InputNode.GetMutable<FUAFUseExternalPoseNodeDesc>().InputPose = FUAFRunAnimNodeData::GetInputPoseVariableReference();
		ControlRigDesc.Input = FUAFAnimNodeDescEx::Make(InputNode, {});

		// Use the control-rig asset (not the plain anim-node one) so the rig's RigVM variables are exposed as public
		// system variables for HandleSetPropertyFromVerse to set.
		TInstancedStruct<FUAFSystemFactoryAsset> UAFSystemFactoryAsset = TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_ControlRig>(FUAFAnimNodeDescEx::Make(BaseNode, {}), ControlRigReference);
		SystemFragmentPtr->CreateSystem(InModifier, UAFSystemFactoryAsset, InMeshImpl);
		SystemFragmentPtr->RunInitialTickInEditor();
	}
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

	// The control-rig system exposes the rig's RigVM variables; setting one writes into its variable store, which
	// FUAFControlRig::MapUAFVariablesToControlRig maps into the running rig.
	const FEntitySkeletonModifierSystemFragment* Fragment = SkeletalAnimation->GetMassFragment<FEntitySkeletonModifierSystemFragment>();
	const FUAFWeakSystemReference RunningSystem = Fragment ? FUAFWeakSystemReference(Fragment->System) : FUAFWeakSystemReference();
	if (!RunningSystem.IsValid())
	{
		return;
	}

	const FAnimNextVariableReference VariableReference = FAnimNextVariableReference::FromName(FName(PropertyName), AssetObject);

	// FVerseValue is not safe to copy and access on a worker thread, so extract on the main thread and set the typed
	// value directly (FUAFWeakSystemReference::SetVariable is any-thread and defers the write to the system).
	if (InVerseValue.Is<double>())
	{
		const double Value = InVerseValue.AsChecked<double>();
		RunningSystem.SetVariable(VariableReference, FAnimNextParamType::GetType<double>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
	}
	else if (InVerseValue.Is<bool>())
	{
		const bool Value = InVerseValue.AsChecked<bool>();
		RunningSystem.SetVariable(VariableReference, FAnimNextParamType::GetType<bool>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
	}
	else if (InVerseValue.Is<int64>())
	{
		const int64 Value = InVerseValue.AsChecked<int64>();
		RunningSystem.SetVariable(VariableReference, FAnimNextParamType::GetType<int64>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
	}
	else if (InVerseValue.Is<FVVector3>())
	{
		const FVector Value = VerseSpatialMath::ToFVector(InVerseValue.AsChecked<FVVector3>());
		RunningSystem.SetVariable(VariableReference, FAnimNextParamType::GetType<FVector>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
	}
	else if (InVerseValue.Is<FVRotation>())
	{
		const FRotator Value = InVerseValue.AsChecked<FVRotation>().Quaternion.Rotator();
		RunningSystem.SetVariable(VariableReference, FAnimNextParamType::GetType<FRotator>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
	}
	else if (InVerseValue.Is<FVTransform>())
	{
		const FVTransform VerseTransform = InVerseValue.AsChecked<FVTransform>();
		const FVector Translation = VerseSpatialMath::ToFVector(VerseTransform.Translation);
		const FQuat Rotation(VerseTransform.Rotation.Quaternion);
		const FVector Scale = VerseSpatialMath::ToFVector(VerseTransform.Scale);
		const FTransform Value(Rotation, Translation, Scale);
		RunningSystem.SetVariable(VariableReference, FAnimNextParamType::GetType<FTransform>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
	}
}

void UEntityControlRigBaseImpl::HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const
{
	// TODO
}

void UEntityControlRigBaseImpl::HandlePause(TInterfaceInstance<verse::modifier> InModifier) const
{
	// TODO
}
