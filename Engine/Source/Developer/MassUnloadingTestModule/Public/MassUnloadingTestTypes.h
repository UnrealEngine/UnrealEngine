// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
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
