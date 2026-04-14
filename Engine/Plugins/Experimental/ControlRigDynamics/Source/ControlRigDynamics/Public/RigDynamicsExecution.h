// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Units/Execution/RigUnit_DynamicHierarchy.h"

#include "RigDynamicsExecution.generated.h"

#define UE_API CONTROLRIGDYNAMICS_API

//======================================================================================================================
// Base struct for all other mutable dynamics nodes
//======================================================================================================================
USTRUCT(meta = (Category = "RigDynamics", NodeColor = "0.6 1.0 0.3", Keywords = "Dynamics", DocumentationPolicy = "Strict"))
struct FRigUnit_DynamicsBaseMutable : public FRigUnitMutable
{
	GENERATED_BODY()
};

//======================================================================================================================
// Base struct for all other non-mutable dynamics nodes
//======================================================================================================================
USTRUCT(meta = (Category = "RigDynamics", NodeColor = "0.6 1.0 0.3", Keywords = "Dynamics", DocumentationPolicy = "Strict"))
struct FRigUnit_DynamicsBase : public FRigUnit
{
	GENERATED_BODY()
};

#undef UE_API

