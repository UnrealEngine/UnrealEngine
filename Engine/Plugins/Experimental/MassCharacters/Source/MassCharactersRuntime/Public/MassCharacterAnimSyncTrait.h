// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassCharacterAnimSyncFragments.h"
#include "MassEntityTraitBase.h"

#include "MassCharacterAnimSyncTrait.generated.h"

class UAnimSequence;

/**
 * Enables bidirectional animation sync between Actor AnimBP and Mass ISKM for this archetype.
 * Without this trait, the AnimSync processor will not run for entities of this archetype.
 * Optionally provides a remap table for sequences not in the ASTP list.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Anim Sync"))
class UMassCharacterAnimSyncTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	// When the Actor returns a UAnimSequence not in the ASTP list, this map
	// provides the fallback ASTP index. Leave empty if all Actor sequences
	// are guaranteed to be in the ASTP list.
	UPROPERTY(EditAnywhere, Category = "Mass|Animation")
	TMap<TObjectPtr<UAnimSequence>, int32> AnimSequenceToIndexOverrides;

protected:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
