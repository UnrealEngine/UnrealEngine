// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityElementTypes.generated.h"

// This is the base class for all lightweight fragments
USTRUCT()
struct FMassFragment
{
	GENERATED_BODY()
};

// This is the base class for types that will only be tested for presence/absence, i.e. Tags.
// Subclasses should never contain any member properties.
USTRUCT()
struct FMassTag
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassChunkFragment
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassSharedFragment
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassConstSharedFragment
{
	GENERATED_BODY()
};

USTRUCT()
struct FMassRelationship
{
	GENERATED_BODY()
};
