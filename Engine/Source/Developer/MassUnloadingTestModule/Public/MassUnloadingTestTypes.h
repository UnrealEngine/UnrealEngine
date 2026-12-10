// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "MassSystem.h"
#include "Subsystems/Subsystem.h"
#include "MassUnloadingTestTypes.generated.h"

/**
 * Mass element types hosted by MassUnloadingTestModule. The module is never referenced by any
 * default load list; tests load it on demand via FModuleManager and simulate its unload, so these
 * types exercise how Mass handles elements whose owning module goes away at runtime.
 */

USTRUCT()
struct FMassUnloadingTestFragment_Int : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	FMassUnloadingTestFragment_Int(const int32 InValue = 0) : Value(InValue) {}
};

/**
 * Fragment with a heap-allocating member and a non-trivial destructor, so tests can verify that
 * instance data of a dying module is destroyed rather than leaked.
 */
USTRUCT()
struct FMassUnloadingTestFragment_Array : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<int32> Value;
};

template<>
struct TMassFragmentTraits<FMassUnloadingTestFragment_Array> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

USTRUCT()
struct FMassUnloadingTestTag : public FMassTag
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassUnloadingTestChunkFragment : public FMassChunkFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	FMassUnloadingTestChunkFragment(const int32 InValue = 0) : Value(InValue) {}
};

USTRUCT()
struct FMassUnloadingTestSparseFragment : public FMassSparseFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	FMassUnloadingTestSparseFragment(const int32 InValue = 0) : Value(InValue) {}
};

USTRUCT()
struct FMassUnloadingTestSharedFragment : public FMassSharedFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	FMassUnloadingTestSharedFragment(const int32 InValue = 0) : Value(InValue) {}
};

/**
 * Sacrificial subsystem: exists so a package that actually "unloads" defines a UE_DEFINE_MASS_SUBSYSTEM_WRAPPER
 * registration, giving tests a wrapper whose FMassSystemBitSet index gets dead-marked and whose resolved registry
 * entry gets swept. Derives from USubsystem directly so no subsystem collection ever instantiates it.
 */
UCLASS()
class UMassUnloadingTestSubsystem : public USubsystem
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassSystem_MassUnloadingTestSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassUnloadingTestSubsystem, FMassSystem_MassUnloadingTestSubsystem, /*GameThreadOnly=*/true, /*ThreadSafeWrite=*/false);
