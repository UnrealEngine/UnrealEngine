// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityElementTypes.h"

#include "MassDebuggerEditorTestTypes.generated.h"

/** Fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 Value = 1;

	UPROPERTY(Transient)
	int32 TransientValue = 0;
};

/** Sparse fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestSparseFragment : public FMassSparseFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 SparseValue = 0;
};

/** Tag used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestTag : public FMassTag
{
	GENERATED_BODY()
};

/** Shared fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestSharedFragment : public FMassSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 SharedValue = 0;
};

/** Const shared fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestConstSharedFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 ConstSharedValue = 0;
};
