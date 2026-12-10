// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualizationTraitSubsystemUtils.h"
#include "Engine/World.h"
#include "MassEntityTemplateRegistry.h"
#include "MassRepresentationSubsystem.h"
#include "MassRepresentationTypes.h"

namespace UE::Mass::Representation::Private
{

bool ShouldBuildVisualization(const FMassEntityTemplateBuildContext& BuildContext, const bool bAllowServerSideVisualization)
{
	return !BuildContext.IsTargetNetMode(NM_DedicatedServer) || bAllowServerSideVisualization;
}

FString DescribeMissingRepresentationSubsystem(const UWorld& World, const TSubclassOf<UMassRepresentationSubsystem> SubsystemClass)
{
	return SubsystemClass
		? FString::Printf(TEXT("class %s not found in %s"), *SubsystemClass->GetName(), *World.GetName())
		: FString::Printf(TEXT("class unset or failed to load in %s"), *World.GetName());
}

UMassRepresentationSubsystem* FindRepresentationSubsystemOrLogFallback(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
	, const TSubclassOf<UMassRepresentationSubsystem> SubsystemClass)
{
	UMassRepresentationSubsystem* Subsystem = SubsystemClass ? Cast<UMassRepresentationSubsystem>(World.GetSubsystemBase(SubsystemClass)) : nullptr;
	if (Subsystem)
	{
		return Subsystem;
	}
	// every trait constructor sets a class, so a null one was cleared or failed to load: as misconfigured as an absent one
	UE_CLOGF(BuildContext.IsBuildingForRuntime(), LogMassRepresentation, Error
		, "Representation subsystem %ls, falling back to UMassRepresentationSubsystem"
		, *DescribeMissingRepresentationSubsystem(World, SubsystemClass));
	return World.GetSubsystem<UMassRepresentationSubsystem>();
}

bool ValidateRepresentationSubsystem(const UObject& Trait, const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
	, const TSubclassOf<UMassRepresentationSubsystem> SubsystemClass, const bool bAllowServerSideVisualization)
{
	if (BuildContext.IsInspectingData() || !ShouldBuildVisualization(BuildContext, bAllowServerSideVisualization))
	{
		return true;
	}
	// the class must be set and, in a Runtime build, present itself: the Runtime fallback to the base is a misconfiguration, not a pass;
	// a validation build's editor world need not create a target-specific class
	if (SubsystemClass && (!BuildContext.IsBuildingForRuntime() || World.GetSubsystemBase(SubsystemClass) != nullptr))
	{
		return true;
	}
	UE_LOGF(LogMassRepresentation, Error, "%ls: representation subsystem %ls"
		, *Trait.GetName(), *DescribeMissingRepresentationSubsystem(World, SubsystemClass));
	return false;
}

} // namespace UE::Mass::Representation::Private
