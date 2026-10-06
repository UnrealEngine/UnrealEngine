// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseConstraints.h"

#include "VVMVersePropertyMetadata.generated.h"

// Stores per-property metadata for a Verse property on UVerseClass/UVerseStruct.
USTRUCT()
struct FVersePropertyMetadata
{
	GENERATED_BODY()

	UPROPERTY()
	FVerseIntConstraints IntConstraints;

	UPROPERTY()
	FVerseDoubleConstraints DoubleConstraints;

	// Access the @field attribute assigns to the value this property promotes into its destination array.
	UPROPERTY()
	FVerseAccessSpecifier AccessSpecifier;

	// Only populated in BPVM
	UPROPERTY()
	FString AIDescription;
};
