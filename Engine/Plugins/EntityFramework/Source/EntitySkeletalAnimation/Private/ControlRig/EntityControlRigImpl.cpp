// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityControlRigImpl.h"

#include "EntitySkeletalAnimation.h"
#include "VerseModifierStack.h"
#include "Assets/AssetTypes.h"
#include "ControlRigTrait.h"
#include "Mass/MassUtils.h"
#include "EntityModifiersUtils.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Variables/AnimNextVariableReference.h"
#include "Mass/EntityModifierRelevancyFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Module/ModuleTaskContext.h"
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

// The task runs after the calling frame, so failures log instead of returning.
template<typename ValueType>
static void QueueSetControlRigVariable(const FUAFWeakSystemReference& InRunningSystem, const FAnimNextVariableReference& InVariable, const ValueType& InValue)
{
	InRunningSystem.QueueTask([InVariable, InValue](const UE::UAF::FModuleTaskContext& InContext)
	{
		if (!InContext.SetVariable(InVariable, InValue))
		{
			UE_LOGF(LogEntitySkeletalAnimation, Warning, "SetProperty: could not set control rig variable '%ls'.", *InVariable.GetName().ToString());
		}
	});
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

	// The control-rig system exposes the rig's RigVM variables. Setting one writes its variable store; the
	// running rig copies from the store each update.
	const FEntitySkeletonModifierSystemFragment* Fragment = SkeletalAnimation->GetMassFragment<FEntitySkeletonModifierSystemFragment>();
	const FUAFWeakSystemReference RunningSystem = Fragment ? FUAFWeakSystemReference(Fragment->System) : FUAFWeakSystemReference();
	if (!RunningSystem.IsValid())
	{
		return;
	}

	// Control rigs cannot declare Input-scope variables, so their public variables live in a
	// module-writable Internal container.
	const FAnimNextVariableReference VariableReference = FAnimNextVariableReference::FromNameUnqualified(FName(PropertyName), AssetObject);

	// FVerseValue is not safe to touch off the main thread. Extract the typed value before queuing.
	if (InVerseValue.Is<double>())
	{
		QueueSetControlRigVariable(RunningSystem, VariableReference, InVerseValue.AsChecked<double>());
	}
	else if (InVerseValue.Is<bool>())
	{
		QueueSetControlRigVariable(RunningSystem, VariableReference, InVerseValue.AsChecked<bool>());
	}
	else if (InVerseValue.Is<int64>())
	{
		QueueSetControlRigVariable(RunningSystem, VariableReference, InVerseValue.AsChecked<int64>());
	}
	else if (InVerseValue.Is<FVVector3>())
	{
		QueueSetControlRigVariable(RunningSystem, VariableReference, VerseSpatialMath::ToFVector(InVerseValue.AsChecked<FVVector3>()));
	}
	else if (InVerseValue.Is<FVRotation>())
	{
		QueueSetControlRigVariable(RunningSystem, VariableReference, InVerseValue.AsChecked<FVRotation>().Quaternion.Rotator());
	}
	else if (InVerseValue.Is<FVTransform>())
	{
		const FVTransform VerseTransform = InVerseValue.AsChecked<FVTransform>();
		const FVector Translation = VerseSpatialMath::ToFVector(VerseTransform.Translation);
		const FQuat Rotation(VerseTransform.Rotation.Quaternion);
		const FVector Scale = VerseSpatialMath::ToFVector(VerseTransform.Scale);
		QueueSetControlRigVariable(RunningSystem, VariableReference, FTransform(Rotation, Translation, Scale));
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
