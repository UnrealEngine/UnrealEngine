// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"

#include "Animation/AnimRootMotionProvider.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "UAF/Attributes/AttributeBindingDataCache.h"
#include "UAF/Attributes/EngineAttributes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbstractSkeletonSetBinding)

#if WITH_EDITOR

void UAbstractSkeletonSetBinding::PostLoad()
{
	Super::PostLoad();

	AddDefaultAttributes();
	FilterOrphanedBindings();

	RegisterSkeletonDelegates();
	RegisterSetCollectionDelegates();
}

void UAbstractSkeletonSetBinding::PreEditUndo()
{
	Super::PreEditUndo();

	UnregisterSkeletonDelegates();
	UnregisterSetCollectionDelegates();
}

void UAbstractSkeletonSetBinding::PostEditUndo()
{
	Super::PostEditUndo();

	RegisterSkeletonDelegates();
	RegisterSetCollectionDelegates();

	OnBindingsChanged();
}

void UAbstractSkeletonSetBinding::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);

	if (PropertyAboutToChange)
	{
		const FName PropertyName = PropertyAboutToChange->GetFName();

		if (PropertyName == GET_MEMBER_NAME_CHECKED(UAbstractSkeletonSetBinding, Skeleton))
		{
			UnregisterSkeletonDelegates();
		}
		else if (PropertyName == GET_MEMBER_NAME_CHECKED(UAbstractSkeletonSetBinding, SetCollection))
		{
			UnregisterSetCollectionDelegates();
		}
	}
}

void UAbstractSkeletonSetBinding::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UAbstractSkeletonSetBinding, Skeleton))
	{
		ClearBindings();
		RegisterSkeletonDelegates();
		OnSkeletonChanged();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UAbstractSkeletonSetBinding, SetCollection))
	{
		ClearBindings();
		RegisterSetCollectionDelegates();
	}
}

#endif // WITH_EDITOR

void UAbstractSkeletonSetBinding::GetPreloadDependencies(TArray<UObject*>& OutDeps)
{
	Super::GetPreloadDependencies(OutDeps);

	if (Skeleton)
	{
		OutDeps.Add(Skeleton);
	}

	if (SetCollection)
	{
		OutDeps.Add(SetCollection);
	}
}

// Bone Bindings

bool UAbstractSkeletonSetBinding::AddBoneToSet(const FName BoneName, const FUAFSetGuid& SetGuid)
{
	if (!SetCollection)
	{
		return false;
	}

	if (!SetCollection->HasSet(SetGuid) && SetGuid.IsValid())
	{
		return false; // Set does not exist
	}

	if (IsBoneInSet(BoneName))
	{
		return false; // Already exists in a set
	}

	Modify();

	FAbstractSkeleton_BoneBinding& Binding = BoneBindings.AddDefaulted_GetRef();
	Binding.BoneName = BoneName;
	Binding.SetGuid = SetGuid;
	
	OnBindingsChanged();

	return true;
}

bool UAbstractSkeletonSetBinding::RemoveBoneFromSet(const FName BoneName)
{
	const int32 BindingIndex = BoneBindings.IndexOfByPredicate([&](const FAbstractSkeleton_BoneBinding& Binding)
	{
		return Binding.BoneName == BoneName;
	});

	if (BindingIndex == INDEX_NONE)
	{
		return false;
	}
	
	Modify();

	BoneBindings.RemoveAtSwap(BindingIndex);
	
	OnBindingsChanged();
	
	return true;
}

bool UAbstractSkeletonSetBinding::IsBoneInSet(const FName BoneName) const
{
	return BoneBindings.ContainsByPredicate([&](const FAbstractSkeleton_BoneBinding& Binding)
	{
		return Binding.BoneName == BoneName;
	});
}

bool UAbstractSkeletonSetBinding::IsBoneInSet(const FName BoneName, const FUAFSetGuid& SetGuid) const
{
	return BoneBindings.ContainsByPredicate([&](const FAbstractSkeleton_BoneBinding& Binding)
	{
		return Binding.BoneName == BoneName && Binding.SetGuid == SetGuid;
	});
}

FUAFSetGuid UAbstractSkeletonSetBinding::GetBoneSet(const FName BoneName)
{
	const FAbstractSkeleton_BoneBinding* const Binding = BoneBindings.FindByPredicate([&](const FAbstractSkeleton_BoneBinding& Binding)
	{
		return Binding.BoneName == BoneName;
	});

	return Binding ? Binding->SetGuid : FUAFSetGuid();
}

const TConstArrayView<FAbstractSkeleton_BoneBinding> UAbstractSkeletonSetBinding::GetBoneBindings() const
{
	return BoneBindings;
}

// Attribute Bindings

void UAbstractSkeletonSetBinding::AddDefaultAttributes()
{
	if (!ContainsAttribute(UE::Anim::IAnimRootMotionProvider::AttributeName))
	{
		AddAttributeToSet(FAnimationAttributeIdentifier(UE::Anim::IAnimRootMotionProvider::AttributeName, INDEX_NONE, NAME_None, FTransformAnimationAttribute::StaticStruct()), FUAFSetGuid());
	}
}

bool UAbstractSkeletonSetBinding::AddAttributeToSet(const FAnimationAttributeIdentifier Attribute, const FUAFSetGuid& SetGuid)
{
	if (IsAttributeInSet(Attribute))
	{
		return false; // Already exists in a named set
	}

	if (SetGuid.IsValid())
	{
		if (!SetCollection || !SetCollection->HasSet(SetGuid))
		{
			return false; // Set does not exist
		}

		if (IsAttributeInSet(Attribute, FUAFSetGuid()))
		{
			// Our attribute existed in the everything set, update it
			FAbstractSkeleton_AttributeBinding* UnboundAttribute = AttributeBindings.FindByPredicate([Attribute, SetGuid](const FAbstractSkeleton_AttributeBinding& Binding)
			{
				return Binding.Attribute == Attribute && !Binding.SetGuid.IsValid();
			});

			if (ensure(UnboundAttribute))
			{
				Modify();

				UnboundAttribute->SetGuid = SetGuid;
				OnBindingsChanged();
				return true;
			}
			else
			{
				return false;
			}
		}
	}

	if (IsAttributeInSet(Attribute, FUAFSetGuid()))
	{
		return false;	// Already exists in the everything set
	}

	Modify();

	FAbstractSkeleton_AttributeBinding& Binding = AttributeBindings.AddDefaulted_GetRef();
	Binding.Attribute = Attribute;
	Binding.SetGuid = SetGuid;
	
	OnBindingsChanged();

	return true;
}

bool UAbstractSkeletonSetBinding::RemoveAttributeFromSet(const FAnimationAttributeIdentifier Attribute)
{
	const int32 BindingIndex = AttributeBindings.IndexOfByPredicate([&](const FAbstractSkeleton_AttributeBinding& Binding)
	{
		return Binding.Attribute == Attribute;
	});

	if (BindingIndex == INDEX_NONE)
	{
		return false;
	}
	
	Modify();

	FAbstractSkeleton_AttributeBinding& Binding = AttributeBindings[BindingIndex];

	if (!Binding.SetGuid.IsValid())
	{
		AttributeBindings.RemoveAtSwap(BindingIndex);
	}
	else
	{
		Binding.SetGuid = FUAFSetGuid();
	}

	OnBindingsChanged();
	
	return true;
}

bool UAbstractSkeletonSetBinding::RemoveAllFromSet(const FUAFSetGuid& SetGuid)
{
	Modify();

	int32 bCountRemoved = 0;

	bCountRemoved += BoneBindings.RemoveAll([&](const FAbstractSkeleton_BoneBinding& Binding)
	{
		return Binding.SetGuid == SetGuid;	
	});

	bCountRemoved += AttributeBindings.RemoveAll([&](const FAbstractSkeleton_AttributeBinding& Binding)
	{
		return Binding.SetGuid == SetGuid;
	});

	if (bCountRemoved > 0)
	{
		OnBindingsChanged();
		return true;
	}

	return false;
}

[[nodiscard]] bool UAbstractSkeletonSetBinding::ContainsAttribute(const FName AttributeName) const
{
	return AttributeBindings.ContainsByPredicate([AttributeName](const FAbstractSkeleton_AttributeBinding& Binding)
	{
		return Binding.Attribute.GetName() == AttributeName;
	});
}

bool UAbstractSkeletonSetBinding::IsAttributeInSet(const FAnimationAttributeIdentifier Attribute) const
{
	return AttributeBindings.ContainsByPredicate([&](const FAbstractSkeleton_AttributeBinding& Binding)
	{
		return Binding.Attribute.GetName() == Attribute.GetName() && Binding.Attribute.GetBoneName() == Attribute.GetBoneName() && Binding.SetGuid.IsValid();
	});
}

bool UAbstractSkeletonSetBinding::IsAttributeInSet(const FAnimationAttributeIdentifier Attribute, const FUAFSetGuid& SetGuid) const
{
	return AttributeBindings.ContainsByPredicate([&](const FAbstractSkeleton_AttributeBinding& Binding)
	{
		return Binding.Attribute.GetName() == Attribute.GetName() && Binding.Attribute.GetBoneName() == Attribute.GetBoneName() && Binding.SetGuid == SetGuid;
	});
}

const TConstArrayView<FAbstractSkeleton_AttributeBinding> UAbstractSkeletonSetBinding::GetAttributeBindings() const
{
	return AttributeBindings;
}

void UAbstractSkeletonSetBinding::ClearBindings()
{
	BoneBindings.Empty();
	AttributeBindings.Empty();

	OnBindingsChanged();
}

void UAbstractSkeletonSetBinding::OnBindingsChanged()
{
	RebuildBindingData();

#if WITH_EDITOR
	// Notify external listeners a change has been made
	OnBindingsChangedDelegate.Broadcast();
#endif
}

void UAbstractSkeletonSetBinding::RebuildBindingData()
{
	UE::UAF::GAttributeBindingDataCache.ResetSetBinding(this);
}

#if WITH_EDITOR

void UAbstractSkeletonSetBinding::RegisterSkeletonDelegates()
{
	if (Skeleton)
	{
		Skeleton->RegisterOnSkeletonHierarchyChanged(USkeleton::FOnSkeletonHierarchyChanged::CreateUObject(this, &UAbstractSkeletonSetBinding::OnSkeletonChanged));
		Skeleton->RegisterOnReferenceSkeletonChanged(USkeleton::FOnReferenceSkeletonChanged::CreateUObject(this, &UAbstractSkeletonSetBinding::OnSkeletonChanged));
	}
}

void UAbstractSkeletonSetBinding::UnregisterSkeletonDelegates()
{
	if (Skeleton)
	{
		Skeleton->UnregisterOnSkeletonHierarchyChanged(this);
		Skeleton->UnregisterOnReferenceSkeletonChanged(this);
	}
}

void UAbstractSkeletonSetBinding::RegisterSetCollectionDelegates()
{
	if (SetCollection)
	{
		SetCollectionChangedHandle = SetCollection->RegisterOnSetsChanged(FSimpleMulticastDelegate::FDelegate::CreateUObject(this, &UAbstractSkeletonSetBinding::OnSetCollectionChanged));
	}
}

void UAbstractSkeletonSetBinding::UnregisterSetCollectionDelegates()
{
	if (SetCollection)
	{
		SetCollection->UnregisterOnSetsChanged(SetCollectionChangedHandle);
	}
}

void UAbstractSkeletonSetBinding::FilterOrphanedBindings()
{
	Modify();
	
	TSet<FUAFSetGuid> ValidSetGuids;

	// While 'None' is not a valid set name, it is used internally
	// to contain known unbound attributes
	ValidSetGuids.Add(FUAFSetGuid());

	if (SetCollection)
	{
		for (const FUAFSet& Set : SetCollection->GetSetHierarchy())
		{
			ValidSetGuids.Add(Set.Guid);
		}
	}

	int32 CountRemoved = 0;

	CountRemoved += BoneBindings.RemoveAll([&](FAbstractSkeleton_BoneBinding& Binding)
	{
		return !ValidSetGuids.Contains(Binding.SetGuid);
	});

	CountRemoved += AttributeBindings.RemoveAll([&](FAbstractSkeleton_AttributeBinding& Binding)
	{
		return !ValidSetGuids.Contains(Binding.SetGuid);
	});

	if (CountRemoved > 0)
	{
		UE_LOGF(LogAnimation, Warning, "Removed %d bindings whilst loading '%ls' due to those sets no longer existing in Set Collection '%ls'",
			CountRemoved,
			*GetFullName(),
			SetCollection ? *SetCollection->GetFullName() : TEXT("None"));
	}

	OnBindingsChanged();
}

#endif // WITH_EDITOR

bool UAbstractSkeletonSetBinding::SetSkeleton(const TObjectPtr<USkeleton> InSkeleton)
{
	if (Skeleton == InSkeleton)
	{
		// Ignore calls to set identical data
		return true;
	}

#if WITH_EDITOR
	UnregisterSkeletonDelegates();
#endif

	Modify();
	Skeleton = InSkeleton;
	ClearBindings();

#if WITH_EDITOR
	RegisterSkeletonDelegates();
#endif

	return true;
}

TObjectPtr<USkeleton> UAbstractSkeletonSetBinding::GetSkeleton() const
{
	return Skeleton;
}

bool UAbstractSkeletonSetBinding::SetSetCollection(const TObjectPtr<UAbstractSkeletonSetCollection> InSetCollection)
{
	if (SetCollection == InSetCollection)
	{
		// Ignore calls to set identical data
		return true;
	}

#if WITH_EDITOR
	UnregisterSetCollectionDelegates();
#endif

	SetCollection = InSetCollection;
	ClearBindings();

#if WITH_EDITOR
	RegisterSetCollectionDelegates();
#endif

	return true;
}

TObjectPtr<const UAbstractSkeletonSetCollection> UAbstractSkeletonSetBinding::GetSetCollection() const
{
	return SetCollection;
}

#if WITH_EDITOR

void UAbstractSkeletonSetBinding::OnSkeletonChanged()
{
	RebuildBindingData();

#if WITH_EDITOR
	// Notify external listeners a change has been made
	OnSkeletonChangedDelegate.Broadcast();
#endif
}

void UAbstractSkeletonSetBinding::OnSetCollectionChanged()
{
	FilterOrphanedBindings();
	OnBindingsChanged();
	RebuildBindingData();
}

FDelegateHandle UAbstractSkeletonSetBinding::RegisterOnBindingsChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate)
{
	return OnBindingsChangedDelegate.Add(InDelegate);
}

bool UAbstractSkeletonSetBinding::UnregisterOnBindingsChanged(const FDelegateHandle InHandle)
{
	return OnBindingsChangedDelegate.Remove(InHandle);
}

FDelegateHandle UAbstractSkeletonSetBinding::RegisterOnSkeletonChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate)
{
	return OnSkeletonChangedDelegate.Add(InDelegate);
}

bool UAbstractSkeletonSetBinding::UnregisterOnSkeletonChanged(const FDelegateHandle InHandle)
{
	return OnSkeletonChangedDelegate.Remove(InHandle);
}

#endif // WITH_EDITOR
