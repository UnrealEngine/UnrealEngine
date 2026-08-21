// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "RigPromise.h"

#include "RigPromiseStore.generated.h"

#define UE_API CONTROLRIG_API

namespace UE::ControlRig::Promises
{
	/** Returns true if the promise system is enabled */
	UE_API bool ArePromisesEnabled();
}

/** Store for tenable and untenable promises. */
USTRUCT()
struct FRigPromiseStore
{
	GENERATED_BODY()

	UE_API bool operator==(const FRigPromiseStore& InOther) const;

	/** Promises for elements that are guaranteed to be constructed */
	UPROPERTY()
	TArray<FRigPromise> TenablePromises;

	/** Promises for elements that are not guaranteed to be constructed */
	UPROPERTY()
	TArray<FRigPromise> UntenablePromises;
};

#undef UE_API
