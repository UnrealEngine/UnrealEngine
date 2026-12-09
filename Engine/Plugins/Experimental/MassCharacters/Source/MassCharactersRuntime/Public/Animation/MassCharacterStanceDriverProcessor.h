// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/MassCharacterLocomotionFragments.h"
#include "Animation/MassCharacterLocomotionSelection.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "MassEntityTraitBase.h"

#include "MassCharacterStanceDriverProcessor.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/** Baseline locomotion: the standing stance and its tuning. */
USTRUCT()
struct FMassCharacterLocomotionParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FMassCharacterStanceAnimSet StandAnimSet;

	UPROPERTY(Transient)
	FMassCharacterLocomotionTuning Tuning;

	/** Degrees per second to turn the mesh toward the actual movement direction. Negative disables, zero snaps. */
	UPROPERTY(Transient)
	float FacingAlignSpeed = -1.0f;

	/** Below this speed the facing offset scales down toward zero. */
	UPROPERTY(Transient)
	float FacingAlignMinSpeed = 0.0f;
};

/** The crouch stance's clips and the speeds they are authored against. */
USTRUCT()
struct FMassCharacterCrouchLocomotionParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FMassCharacterStanceAnimSet CrouchAnimSet;

	UPROPERTY(Transient)
	FMassCharacterLocomotionTuning Tuning;

	UPROPERTY(Transient)
	uint8 StanceIndex = UE::MassCharacters::Locomotion::CrouchStanceIndex;
};

/** Present only on configs that can crouch, so the crouch driver matches no other archetype. */
USTRUCT()
struct FMassCharacterCrouchStanceTag : public FMassTag
{
	GENERATED_BODY()
};

/**
 * Client side. The standing baseline: offers the slot a pose selected from movement, at priority zero and
 * unconditionally. Also owns the facing angle, measured against the clip it selected.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Locomotion Driver"))
class UMassCharacterLocomotionDriverProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterLocomotionDriverProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Client side. Overrides locomotion with the crouch clip set while the entity is crouching. Gates on the
 * crouch tag and the replicated stance, then uses the shared stance evaluator.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Crouch Locomotion Driver"))
class UMassCharacterCrouchDriverProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterCrouchDriverProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/** Adds the baseline locomotion pipeline: the full body slot, facing, locomotion state and the stand clips. */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Locomotion"))
class UMassCharacterLocomotionTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	UE_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;

	UE_API virtual bool ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World,
		FAdditionalTraitRequirements& OutTraitRequirements) const override;

	UPROPERTY(EditAnywhere, Category = Locomotion)
	FMassCharacterStanceAnimSet StandAnimSet;

	UPROPERTY(EditAnywhere, Category = Locomotion)
	FMassCharacterLocomotionTuning Tuning;

	/** Degrees per second to turn the mesh toward the actual movement direction. Negative disables, zero snaps. */
	UPROPERTY(EditAnywhere, Category = Locomotion)
	float FacingAlignSpeed = -1.0f;

	UPROPERTY(EditAnywhere, Category = Locomotion, meta = (EditCondition = "FacingAlignSpeed >= 0.0"))
	float FacingAlignMinSpeed = 0.0f;
};

/**
 * Opts a config into crouch locomotion. Additive: without it an entity has no crouch clips, parameters or
 * tag. The tag marks that the config can crouch; the replicated stance says whether it is crouching now.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Crouch Locomotion"))
class UMassCharacterCrouchLocomotionTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	UE_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;

	UE_API virtual bool ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World,
		FAdditionalTraitRequirements& OutTraitRequirements) const override;

	UPROPERTY(EditAnywhere, Category = Locomotion)
	FMassCharacterStanceAnimSet CrouchAnimSet;

	UPROPERTY(EditAnywhere, Category = Locomotion)
	FMassCharacterLocomotionTuning Tuning;

	/** The stance value this driver answers to. The game's extractor has to write the same value. */
	UPROPERTY(EditAnywhere, Category = Locomotion, meta = (ClampMin = "1"))
	uint8 StanceIndex = UE::MassCharacters::Locomotion::CrouchStanceIndex;
};

#undef UE_API
