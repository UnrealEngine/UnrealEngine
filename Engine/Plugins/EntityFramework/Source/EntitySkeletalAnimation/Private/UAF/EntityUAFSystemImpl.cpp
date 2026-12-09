// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/EntityUAFSystemImpl.h"

#include "EntityModifiersUtils.h"
#include "Assets/AssetTypes.h"
#include "EntitySkeletalAnimation.h"
#include "EntitySkeleton.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/MassUtils.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "Module/AnimNextModule.h"
#include "Module/UAFSystemAssetData.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "MeshEntityComponentImpl_Skinned.h"

TNotNull<UClass*> UEntityUAFSystemImpl::GetModifierType() const
{
	return verse::modifier::StaticClass();
}

TNotNull<UStruct*> UEntityUAFSystemImpl::GetValueType() const
{
	return verse::skeleton::StaticClass();
}

UClass* UEntityUAFSystemImpl::GetImplType() const
{
	return verse::uaf_system::StaticClass();
}

void UEntityUAFSystemImpl::OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	FEntityTimerFragment TimerFragment(SkeletalAnimation, std::numeric_limits<double>::infinity());
	FEntitySkeletonModifierSystemFragment SystemFragment;
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(),
	{
		FConstStructView::Make(TimerFragment),
		FConstStructView::Make(SystemFragment),
	}));
}

void UEntityUAFSystemImpl::OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{
	using namespace verse::Modifiers;
	
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityUAFSystemImpl::OnModifierDestroy: Destroying Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));

	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(SkeletalAnimation, SkeletalAnimation->GetMassEntityHandle());
	SkeletalAnimation->SetMassEntityHandle(FMassEntityHandle());
}

void UEntityUAFSystemImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;
	
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	
	FEntitySkeletonModifierSystemFragment* SystemFragment = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(InModifier);
	if (ensure(SystemFragment))
	{
		if (SystemFragment->IsValid())
		{
			return;
		}
		
		const TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
		UObject* Object = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;

		// NullAllowed: the asset may not be async-loaded yet.
		const UUAFSystem* System = CastChecked<UUAFSystem>(Object, ECastCheckedType::NullAllowed);

		TInstancedStruct<FUAFSystemFactoryAsset> UAFSystemFactoryAsset = TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_System>(System);
		SystemFragment->CreateSystem(InModifier, UAFSystemFactoryAsset, InMeshImpl);
		SystemFragment->RunInitialTickInEditor();
	}
}

template<typename ValueType>
static void QueueSetVariable(const FUAFWeakSystemReference& InRunningSystem, const FAnimNextVariableReference& InVariable, const ValueType& InValue)
{
	InRunningSystem.QueueTask([InVariable, InValue](const UE::UAF::FModuleTaskContext& InContext)
	{
		if (!InContext.SetVariable(InVariable, InValue))
		{
			UE_LOGF(LogEntitySkeletalAnimation, Warning, "SetProperty: could not set UAF system variable '%ls'.", *InVariable.GetName().ToString());
		}
	});
}

void UEntityUAFSystemImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue, TNotNull<UObject*> InAsset) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	// Setting a public variable writes directly into the running UAF system's variable store
	const FEntitySkeletonModifierSystemFragment* Fragment = SkeletalAnimation->GetMassFragment<FEntitySkeletonModifierSystemFragment>();
	const FUAFWeakSystemReference RunningSystem = Fragment ? FUAFWeakSystemReference(Fragment->System) : FUAFWeakSystemReference();
	if (!RunningSystem.IsValid())
	{
		return;
	}

	// Attempt to reconstruct variable reference from name and owning asset 
	const FAnimNextVariableReference VariableReference = FAnimNextVariableReference::FromNameUnqualified(FName(PropertyName), InAsset);

	// FVerseValue is not safe to touch off the main thread. Extract the typed value before queuing.
	if (NewValue.Is<double>())
	{
		QueueSetVariable(RunningSystem, VariableReference, NewValue.AsChecked<double>());
	}
	else if (NewValue.Is<bool>())
	{
		QueueSetVariable(RunningSystem, VariableReference, NewValue.AsChecked<bool>());
	}
	else if (NewValue.Is<int64>())
	{
		QueueSetVariable(RunningSystem, VariableReference, NewValue.AsChecked<int64>());
	}
	else if (NewValue.Is<FVVector3>())
	{
		QueueSetVariable(RunningSystem, VariableReference, VerseSpatialMath::ToFVector(NewValue.AsChecked<FVVector3>()));
	}
	else if (NewValue.Is<FVRotation>())
	{
		QueueSetVariable(RunningSystem, VariableReference, NewValue.AsChecked<FVRotation>().Quaternion.Rotator());
	}
	else if (NewValue.Is<FVTransform>())
	{
		const FVTransform VerseTransform = NewValue.AsChecked<FVTransform>();
		const FVector Translation = VerseSpatialMath::ToFVector(VerseTransform.Translation);
		const FQuat Rotation(VerseTransform.Rotation.Quaternion);
		const FVector Scale = VerseSpatialMath::ToFVector(VerseTransform.Scale);
		QueueSetVariable(RunningSystem, VariableReference, FTransform(Rotation, Translation, Scale));
	}
}
