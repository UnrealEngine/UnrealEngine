// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassDistanceVisualizationTrait.h"
#include "MassEntityTraitBase.h"
#include "MassEntityTemplateRegistry.h"
#include "MassRepresentationSubsystem.h"
#include "MassEntityConfigValidationTestTypes.generated.h"

/** Adds FTransformFragment and a shared fragment holding Value, so two instances with different values conflict. */
UCLASS(Hidden)
class UMassTestParamTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;

	UPROPERTY()
	float Value = 0.f;

	/** Also adds FTestTag_A, so a build that included this instance is distinguishable from one that did not. */
	UPROPERTY()
	bool bAddMarkerTag = false;

	/** Wraps the value in its own shared struct instead of the entity manager's deduplicated one, so equal values are distinct instances. */
	UPROPERTY()
	bool bDistinctSharedInstance = false;

	/** Adds the value as a mutable FTestSharedFragment_Float through AddSharedFragment instead of the const shared fragment. */
	UPROPERTY()
	bool bMutableSharedFragment = false;
};

/** Adds what UMassVisualizationTrait requires from its neighbors: FTransformFragment, FMassActorFragment and FMassViewerInfoFragment. */
UCLASS(Hidden)
class UMassTestVisualizationRequirementsTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};

/** Records what the build context answers on every BuildTemplate call and counts the calls that were allowed to mutate the world. */
UCLASS(Hidden)
class UMassTestRecordingTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	struct FRecord
	{
		ENetMode NetMode = NM_MAX;
		EProcessorExecutionFlags ExecutionFlags = EProcessorExecutionFlags::None;
		EMassTemplateBuildPurpose Purpose = EMassTemplateBuildPurpose::Runtime;
	};

	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;

	static void Reset();

	static TArray<FRecord> Records;
	static int32 RuntimeSideEffects;
};

/** A representation subsystem class no world ever creates, for traits configured with a class that has no instance. */
UCLASS(Hidden)
class UMassTestAbsentRepresentationSubsystem : public UMassRepresentationSubsystem
{
	GENERATED_BODY()

protected:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override
	{
		return false;
	}
};

/**
 * UMassDistanceVisualizationTrait with the static mesh desc registration off: a Runtime build of the empty test desc would warn from
 * FindOrAddStaticMeshDesc, and the tests measure only the subsystem check in the inherited ValidateTemplate.
 */
UCLASS(Hidden)
class UMassTestDistanceVisualizationTrait : public UMassDistanceVisualizationTrait
{
	GENERATED_BODY()

public:
	UMassTestDistanceVisualizationTrait()
	{
		bRegisterStaticMeshDesc = false;
	}
};
