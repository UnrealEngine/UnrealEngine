// Copyright Epic Games, Inc. All Rights Reserved.

#include "Transform/TransformConstraintUtil.h"

#include "ConstraintsManager.h"
#include "TransformableHandle.h"
#include "TransformableRegistry.h"
#include "TransformConstraint.h"

#include "UObject/Object.h"

namespace UE::TransformConstraintUtil
{

namespace Private
{

uint32 GetHandleHash(const UObject* InObject, const FName& InAttachmentName)
{
	if (InObject)
	{
		const FTransformableRegistry& Registry = FTransformableRegistry::Get();
		if (const FTransformableRegistry::GetHashFuncT HashFunction = Registry.GetHashFunction(InObject->GetClass()))
		{
			return HashFunction(InObject, InAttachmentName);
		}
	}

	return 0;
}

}

const TArray< TWeakObjectPtr<UTickableConstraint> >& FConstraintsInteractionCache::Get(const UObject* InObject, const FName& InAttachmentName)
{
	const uint32 HandleHash = Private::GetHandleHash(InObject, InAttachmentName);
	if (HandleHash == 0)
	{
		static const TArray< TWeakObjectPtr<UTickableConstraint> > Empty;
		return Empty;
	}

	return Get(HandleHash, InObject->GetWorld());
}

bool FConstraintsInteractionCache::HasAnyActiveConstraint(const UObject* InObject, const FName& InAttachmentName)
{
	const uint32 HandleHash = Private::GetHandleHash(InObject, InAttachmentName);
	if (HandleHash == 0)
	{
		return false;
	}
	
	return HasAnyActiveConstraint(HandleHash, InObject->GetWorld());
}
	
TOptional<FTransform> FConstraintsInteractionCache::GetParentTransform(const UObject* InObject, const FName& InAttachmentName)
{
	const uint32 HandleHash = Private::GetHandleHash(InObject, InAttachmentName);
	if (HandleHash == 0)
	{
		static const TOptional<FTransform> Invalid;
		return Invalid;
	}

	return GetParentTransform(HandleHash, InObject->GetWorld());
}

const TArray< TWeakObjectPtr<UTickableConstraint> >& FConstraintsInteractionCache::Get(const uint32 InHandleHash, UWorld* InWorld)
{
	static const TArray< TWeakObjectPtr<UTickableConstraint> > Empty;
	if (!ensure(InHandleHash != 0 && InWorld))
	{
		return Empty;
	}

	if (TArray< TWeakObjectPtr<UTickableConstraint> >* FoundConstraints = PerHandleConstraints.Find(InHandleHash))
	{
		return *FoundConstraints;
	}
	
	static constexpr bool bSorted = true;
	const FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
	const TArray< TWeakObjectPtr<UTickableConstraint> > Constraints = Controller.GetParentConstraints(InHandleHash, bSorted);

	TArray< TWeakObjectPtr<UTickableConstraint> >& TransformConstraints = PerHandleConstraints.Add(InHandleHash);
	TransformConstraints = Constraints.FilterByPredicate([](const TWeakObjectPtr<UTickableConstraint>& WeakConstraint)
	{
		return Cast<UTickableTransformConstraint>(WeakConstraint.Get()) != nullptr;
	});
	return TransformConstraints;
}

bool FConstraintsInteractionCache::HasAnyActiveConstraint(const uint32 InHandleHash, UWorld* InWorld)
{
	const TArray< TWeakObjectPtr<UTickableConstraint> >& TransformConstraints = Get(InHandleHash, InWorld);
	return FTransformConstraintUtils::GetLastActiveConstraintIndex(TransformConstraints) != INDEX_NONE;
}

TOptional<FTransform> FConstraintsInteractionCache::GetParentTransform(const uint32 InHandleHash, UWorld* InWorld)
{
	const TArray< TWeakObjectPtr<UTickableConstraint> >& TransformConstraints = Get(InHandleHash, InWorld);
	const int32 ConstraintsIndex = FTransformConstraintUtils::GetLastActiveConstraintIndex(TransformConstraints);
	if (ConstraintsIndex != INDEX_NONE)
	{
		UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(TransformConstraints[ConstraintsIndex].Get());
		if (Constraint && Constraint->ParentTRSHandle)
		{
			return Constraint->ParentTRSHandle->GetGlobalTransform();	
		}
	}

	static const TOptional<FTransform> Invalid;
	return Invalid;
}
	
void FConstraintsInteractionCache::Reset()
{
	PerHandleConstraints.Reset();
}

void FConstraintsInteractionCache::RegisterNotifications(UWorld* InWorld)
{
	FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
	ConstraintsNotificationHandle =
		Controller.GetNotifyDelegate().AddLambda([this](EConstraintsManagerNotifyType InNotifyType, UObject* InObject)
	{
		if (InNotifyType == EConstraintsManagerNotifyType::GraphUpdated)
		{
			Reset();
		}
	});
}

void FConstraintsInteractionCache::UnregisterNotifications(UWorld* InWorld)
{
	if (ConstraintsNotificationHandle.IsValid())
	{
		FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
		Controller.GetNotifyDelegate().Remove(ConstraintsNotificationHandle);
		ConstraintsNotificationHandle.Reset();
	}
}
	
}
