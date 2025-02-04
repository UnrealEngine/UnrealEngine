// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"

#include "Delegates/IDelegateInstance.h"

#include "UObject/WeakObjectPtr.h"

class UWorld;
class UTickableConstraint;

namespace UE::TransformConstraintUtil
{

/**
 * FConstraintsInteractionCache is designed to minimize the number of requests made to the ConstraintManager and thus improve performance.
 * it is particularly useful for interface components that need to be updated frequently.
 * note that PerHandleConstraints is reset when the constraint graph is updated, to keep it synchronized.
 */
	
struct CONSTRAINTS_API FConstraintsInteractionCache
{
public:
	void Reset();

	const TArray< TWeakObjectPtr<UTickableConstraint> >& Get(const UObject* InObject, const FName& InAttachmentName);
	bool HasAnyActiveConstraint(const UObject* InObject, const FName& InAttachmentName);
	TOptional<FTransform> GetParentTransform(const UObject* InObject, const FName& InAttachmentName);
	
	const TArray< TWeakObjectPtr<UTickableConstraint> >& Get(const uint32 InHandleHash, UWorld* InWorld);
	bool HasAnyActiveConstraint(const uint32 InHandleHash, UWorld* InWorld);
	TOptional<FTransform> GetParentTransform(const uint32 InHandleHash, UWorld* InWorld);

	void RegisterNotifications(UWorld* InWorld);
	void UnregisterNotifications(UWorld* InWorld);

private:
	
	TMap<uint32, TArray< TWeakObjectPtr<UTickableConstraint> >> PerHandleConstraints;
	FDelegateHandle ConstraintsNotificationHandle;
};
	
}
