// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/EntityUAFSystemImpl.h"

#include "EntityModifiersUtils.h"
#include "Assets/AssetTypes.h"
#include "EntitySkeletalAnimation.h"
#include "EntitySkeleton.h"
#include "Mass/EntityModifierRelevancyFragment.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/MassUtils.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "Module/AnimNextModule.h"
#include "Module/UAFSystemAssetData.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"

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

void UEntityUAFSystemImpl::OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const
{
	UEntitySkeletonModifierStackImpl* StackImpl = Cast<UEntitySkeletonModifierStackImpl>(InTarget);
	FMeshEntityComponentImpl_Skinned* MeshImpl = StackImpl ? StackImpl->GetMeshImpl() : nullptr;
	if (MeshImpl)
	{
		EnsureUAFDataPresent(InModifier, MeshImpl);
	}
}

void UEntityUAFSystemImpl::OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	FEntityTimerFragment TimerFragment(SkeletalAnimation, std::numeric_limits<double>::infinity());
	FEntitySkeletonModifierSystemFragment SystemFragment;
	FEntityModifierRelevancyFragment RelevancyFragment(SkeletalAnimation);
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(),
	{ 
		FConstStructView::Make(TimerFragment), 
		FConstStructView::Make(SystemFragment),
		FConstStructView::Make(RelevancyFragment),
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

void UEntityUAFSystemImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const
{
	// No variables exposed in iteration 1.
}
