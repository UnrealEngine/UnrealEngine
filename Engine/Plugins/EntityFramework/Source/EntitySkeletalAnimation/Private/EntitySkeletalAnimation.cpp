// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletalAnimation.h"

#include "EngineLogs.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "EntitySkeletalAnimation.gen.ipp"
#include "IEntitySkeletonModifierImplInterface.h"
#include "SceneGraph.has_skeletal_animation.gen.ipp"
#include "SceneGraph.skeletal_animation_base.gen.ipp"
#include "SceneGraph.skeletal_animation.gen.ipp"
#include "ISolarisModule.h"
#include "MeshEntityComponent.h"
#include "VerseModifierStack.h"
#include "Assets/AssetTypes.h"
#include "Factory/AnimGraphFactory.h"
#include "Module/AnimNextModule.h"
#include "UObject/UObjectIterator.h"
#include "EntityModifiersUtils.h"
#include "SimulationEntity.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"

DEFINE_LOG_CATEGORY(LogEntitySkeletalAnimation);

void UEntitySkeletalAnimationBase::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UEntitySkeletalAnimationBase* This = static_cast<UEntitySkeletalAnimationBase*>(InThis);

	Super::AddReferencedObjects(InThis, Collector);

	This->GraphReference.AddReferencedObjects(Collector);
}

namespace verse
{

SKELETAL_ANIMATION_IMPL();

namespace SceneGraph
{

	TNonNullPtr<modifier_stack> MakeSkeletonModifierStack()
	{
		TNonNullPtr<modifier_stack> NewModifierStack = NewObject<modifier_stack>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());
		NewModifierStack->SetImplClass(UEntitySkeletonModifierStackImpl::StaticClass());
		return NewModifierStack;
	}

}

namespace SkeletalAnimation
{
	bool IsOutputObservable(TNonNullPtr<verse::modifier_stack> InModifierStack)
	{
		// For now, we can avoid doing actual animation work on servers as neither users nor Verse can observe the output of animation
		if (const UWorld* World = InModifierStack->GetWorld())
		{
			return World->GetNetMode() != NM_DedicatedServer;
		}

		return false;
	}

	namespace Private
	{
		// Global map of asset class path -> modifier implementations
		static TMap<FTopLevelAssetPath, const IEntitySkeletonModifierImplInterface*> GImplMap;
	}
}

void skeletal_animation::RegisterTypes()
{
	SkeletalAnimation::Private::GImplMap.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UClass* Class = *It;
		if (Class->ImplementsInterface(UEntitySkeletonModifierImplInterface::StaticClass()))
		{
			if (!Class->HasAnyClassFlags(CLASS_Abstract))
			{
				IEntitySkeletonModifierImplInterface* SkeletonModifierImpl = Cast<IEntitySkeletonModifierImplInterface>(Class->GetDefaultObject());
				check(SkeletonModifierImpl);
				ensure(!SkeletalAnimation::Private::GImplMap.Contains(SkeletonModifierImpl->GetClassKeyType()));
				SkeletalAnimation::Private::GImplMap.Add(SkeletonModifierImpl->GetClassKeyType(), SkeletonModifierImpl);
			}
		}
	}
}

void skeletal_animation::UnregisterTypes()
{
	SkeletalAnimation::Private::GImplMap.Empty();
}

const IEntitySkeletonModifierImplInterface* skeletal_animation::GetImplForModifier(TInterfaceInstance<verse::modifier> InModifier)
{
	// We may be keyed off the asset if this is a skeletal_animation
	if (verse::skeletal_animation* SkeletalAnimation = Cast<verse::skeletal_animation>(InModifier.GetObject().Get()))
	{
		return SkeletalAnimation::Private::GImplMap.FindRef(SkeletalAnimation->GetAsset()->GetClass()->GetClassPathName());
	}
	// We may be keyed off the modifier itself if it is not a skeletal_animation
	else if (const IEntitySkeletonModifierImplInterface* Modifier = SkeletalAnimation::Private::GImplMap.FindRef(InModifier.GetObject().Get()->GetClass()->GetClassPathName()))
	{
		return Modifier;
	}

	return nullptr;
}

TValueOrError<UObject*, skeletal_animation::EAssetError> skeletal_animation::GetUEAsset() const
{
	TNonNullPtr<asset> VerseAsset = GetAsset();
	if (UObject* Asset = VerseAsset->GetSoftObjectPtr().Get())
	{
		return MakeValue(Asset);
	}
	return MakeError(EAssetError::UnloadedAsset);
}

TNonNullPtr<asset> skeletal_animation::GetAsset() const
{
	return static_cast<asset*>(InternalAsset->GetObject().Get());
}

float skeletal_animation::GetPlayRate() const
{
	// TODO: This should be gleaned from reflected params
	return 1.0;
}

float skeletal_animation::GetStartOffset() const
{
	// TODO: This should be gleaned from reflected params
	return 0.0;
}

void skeletal_animation::OnBindToStack()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnBindToStack.", *verse::Modifiers::NetModeToString(this));
}

void skeletal_animation::OnModifierAdded()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnModifierAdded.", *verse::Modifiers::NetModeToString(this));

	check(GetStack());

	// Should have a world by now
	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return;
	}

	if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
	{
		ImplInterface->OnSkeletonModifierAdded(this, GetStack());
	}
}

void skeletal_animation::OnModifierRemoved()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnModifierRemoved.", *verse::Modifiers::NetModeToString(this));

	check(GetStack());

	if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
	{
		ImplInterface->OnSkeletonModifierRemoved(this, GetStack());
	}
}

void skeletal_animation::OnUnbindFromStack()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnUnbindFromStack.", *verse::Modifiers::NetModeToString(this));
}

bool skeletal_animation::RequestResourcesReady()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestResourcesReady.", *verse::Modifiers::NetModeToString(this));

	RequestAssetLoad();

	TNonNullPtr<verse::asset> VerseAsset = GetAsset();
	return GetEntity() != nullptr && VerseAsset->GetSoftObjectPtr().IsValid();
}

TOptional<double> skeletal_animation::GetLifetime() const
{
	if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
	{
		return ImplInterface->GetLifetime(const_cast<skeletal_animation*>(this));
	}
	return TOptional<double>(std::numeric_limits<double>::infinity());
}

void skeletal_animation::OnTimerCompleted()
{
#if WITH_SERVER_CODE
	UWorld* World = GetWorld();
	if (World && (World->IsNetMode(NM_DedicatedServer) || World->IsNetMode(NM_Standalone)))
	{
		if (verse::modifier_stack* Stack = GetStack())
		{
			Stack->CancelOnServer(GetCancelable());
		}
	}
#endif
}

void skeletal_animation::OnBindToWorld()
{
	// Cache our impl so we dont need to look it up each time (and because it may be invalid at unbind time during GC)
	WeakImpl = Cast<IEntitySkeletonModifierImplInterface>(SkeletalAnimation::Private::GImplMap.FindRef(GetAsset()->GetClass()->GetClassPathName()));

	if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
	{
		ImplInterface->OnSkeletonModifierBindToWorld(this);
	}
}

void skeletal_animation::OnUnbindFromWorld()
{
	if (!Implements<verse::modifier>())
	{
		return;
	}
	const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get();
	if (!ImplInterface)
	{
		return;
	}
	ImplInterface->OnSkeletonModifierUnbindFromWorld(this);
}

void skeletal_animation::RequestAssetLoad()
{
	TNonNullPtr<verse::asset> VerseAsset = GetAsset();
	if (VerseAsset->GetSoftObjectPtr().IsValid())
	{
		// Already loaded, nothing to do
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Asset already loaded.", *Modifiers::NetModeToString(this));
		return;
	}
	
	if (AssetLoadHandle.IsValid())
	{
		// Request already in progress, nothing to do
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Async load in progress", *Modifiers::NetModeToString(this));
		return;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Requesting async load", *Modifiers::NetModeToString(this));

	// Request asset to be loaded before we add to the stack
	AssetLoadHandle = VerseAsset->AsyncLoad(FStreamableDelegate::CreateWeakLambda(this, [this]()
	{
		TValueOrError<UObject*, skeletal_animation::EAssetError> AssetOrError = GetUEAsset();
		ensure(AssetOrError.HasValue());

		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Async load complete", *Modifiers::NetModeToString(this));

		if (verse::modifier_stack* Stack = GetStack())
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: NotifyModifierResourcesReady", *Modifiers::NetModeToString(this));
			Stack->NotifyModifierResourcesReady();
		}

		AssetLoadHandle.Reset();
	}));
	
	ensure(AssetLoadHandle.IsValid());
}

void skeletal_animation::NativeConstructInternal()
{
	BindToEntity();
}

void skeletal_animation::SetProperty(verse::string const& InPropertyName, FVerseValue const& NewValue, bool bMarkDirty)
{
	if (const IEntitySkeletonModifierImplInterface* ImplInterface = Cast<IEntitySkeletonModifierImplInterface>(SkeletalAnimation::Private::GImplMap.FindRef(GetAsset()->GetClass()->GetClassPathName())))
	{
		ImplInterface->HandleSetPropertyFromVerse(this, InPropertyName, NewValue);
	}
}

}
