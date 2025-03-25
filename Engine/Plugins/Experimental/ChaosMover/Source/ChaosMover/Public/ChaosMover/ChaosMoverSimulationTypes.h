// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Declares.h"
#include "CollisionQueryParams.h"
#include "MoverSimulationTypes.h"

#include "ChaosMoverSimulationTypes.generated.h"

namespace UE::ChaosMover
{
	struct FSimulationInputData
	{
		void Reset()
		{
			InputCmd.Reset();
			InputParams.Empty();
		}

		mutable FMoverInputCmdContext InputCmd; // can be overridden by network physics
		FMoverDataCollection InputParams;
	};

	using FSimulationOutputData = ::UE::Mover::FSimulationOutputData;

} // namespace UE::ChaosMover

// Data block containing all default inputs required by the Chaos Mover simulation
USTRUCT()
struct CHAOSMOVER_API FChaosMoverSimulationDefaultInputs : public FMoverDataStructBase
{
	GENERATED_BODY()

	FChaosMoverSimulationDefaultInputs()
	{
		Reset();
	}

	void Reset();

	/** return newly allocated copy of this FMoverDataStructBase. MUST be overridden by derived types. */
	virtual FMoverDataStructBase* Clone() const override
	{
		return new FChaosMoverSimulationDefaultInputs();
	}

	/** Gets the type info of this FMoverDataStructBase. MUST be overridden by derived types. */
	virtual UScriptStruct* GetScriptStruct() const override
	{
		return StaticStruct();
	}

	FCollisionResponseParams CollisionResponseParams;
	FCollisionQueryParams CollisionQueryParams;
	FVector UpDir;
	FVector Gravity;
	Chaos::FPhysicsObjectHandle PhysicsObject;
	AActor* OwningActor;
	ECollisionChannel CollisionChannel;
	float BoundingCylinderRadius;
	float BoundingCylinderfHeight;
};
