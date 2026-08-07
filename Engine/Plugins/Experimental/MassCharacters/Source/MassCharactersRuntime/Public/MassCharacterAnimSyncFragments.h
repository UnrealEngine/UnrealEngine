// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"

#include "MassCharacterAnimSyncFragments.generated.h"

class UAnimSequence;

/**
 * Per-archetype parameters for animation sync between Actor and ISKM.
 * Presence of this fragment enables the AnimSync processor for the archetype.
 * The optional remap table provides fallback ASTP indices for sequences
 * not present in the ASTP sequence list.
 */
USTRUCT()
struct FMassCharacterAnimSyncParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	// When the Actor returns a UAnimSequence not in the ASTP list, this map
	// provides the fallback ASTP index.
	UPROPERTY(EditAnywhere, Category = Animation)
	TMap<TObjectPtr<UAnimSequence>, int32> AnimSequenceToIndexOverrides;
};
