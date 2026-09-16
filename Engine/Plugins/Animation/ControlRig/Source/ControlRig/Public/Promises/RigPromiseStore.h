// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"
#include "RigPromise.h"

#include "RigPromiseStore.generated.h"

#define UE_API CONTROLRIG_API

namespace UE::ControlRig::Promises
{
	/** Returns true if the promise system is enabled */
	UE_API bool ArePromisesEnabled();
}

/** Flags for the rig promise store */
UENUM()
enum class ERigPromiseStoreFlags : uint8
{
	CRP_None = 0,

	/** Set when the store was ever initialized. */
	CRP_Initialized = 1 << 0
};
ENUM_CLASS_FLAGS(ERigPromiseStoreFlags);

/** Store for tenable and untenable promises. */
USTRUCT()
struct FRigPromiseStore
{
	GENERATED_BODY()

	[[nodiscard]] UE_API bool ArePromisesEqual(const FRigPromiseStore& InOther) const;

	/** Sets the stored promises */
	UE_API void SetPromises(
		const TArray<FRigPromise>& InTenablePromises,
		const TArray<FRigPromise>& InUntenablePromises);

	/** Returns promises for elements that are guaranteed to be constructed */
	const TArray<FRigPromise>& GetTenablePromises() const
	{
		return TenablePromises;
	}

	/** Returns promises for elements that are not guaranteed to be constructed */
	const TArray<FRigPromise>& GetUntenablePromises() const
	{
		return UntenablePromises;
	}

#if WITH_EDITORONLY_DATA
	/** Returns flags for this store */
	ERigPromiseStoreFlags GetFlags() const
	{
		return Flags;
	}
#endif

private:
#if WITH_EDITORONLY_DATA
	UPROPERTY()
	ERigPromiseStoreFlags Flags = ERigPromiseStoreFlags::CRP_None;
#endif

	/** Promises for elements that are guaranteed to be constructed */
	UPROPERTY()
	TArray<FRigPromise> TenablePromises;

	/** Promises for elements that are not guaranteed to be constructed */
	UPROPERTY()
	TArray<FRigPromise> UntenablePromises;
};

#undef UE_API
