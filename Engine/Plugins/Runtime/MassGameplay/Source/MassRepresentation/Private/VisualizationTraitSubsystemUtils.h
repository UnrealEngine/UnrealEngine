// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SubclassOf.h"

class UMassRepresentationSubsystem;
class UObject;
class UWorld;
struct FMassEntityTemplateBuildContext;

/** The representation subsystem handling shared by the visualization traits' BuildTemplate and ValidateTemplate. */
namespace UE::Mass::Representation::Private
{
	/** Whether a build for the context's target builds visualization at all: not on a dedicated server unless bAllowServerSideVisualization. */
	bool ShouldBuildVisualization(const FMassEntityTemplateBuildContext& BuildContext, bool bAllowServerSideVisualization);

	/**
	 * "class <Name> not found in <World>" or "class unset or failed to load in <World>": the wording the visualization traits share
	 * for a missing subsystem.
	 */
	FString DescribeMissingRepresentationSubsystem(const UWorld& World, TSubclassOf<UMassRepresentationSubsystem> SubsystemClass);

	/**
	 * The instance of SubsystemClass in World, or the base UMassRepresentationSubsystem when SubsystemClass is unset or has no
	 * instance there. A Runtime build logs every fallback as an Error; a Validation build leaves that to
	 * ValidateRepresentationSubsystem, and an Inspection build logs nothing. Null only when neither exists.
	 */
	UMassRepresentationSubsystem* FindRepresentationSubsystemOrLogFallback(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
		, TSubclassOf<UMassRepresentationSubsystem> SubsystemClass);

	/**
	 * The ValidateTemplate half of the contract: false, logged as an Error naming Trait, when a build for the context's target would
	 * register with the subsystem and SubsystemClass is unset or, in a Runtime build, has no instance in World. The inspection world
	 * has no subsystems by design and always passes.
	 */
	bool ValidateRepresentationSubsystem(const UObject& Trait, const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
		, TSubclassOf<UMassRepresentationSubsystem> SubsystemClass, bool bAllowServerSideVisualization);
}
