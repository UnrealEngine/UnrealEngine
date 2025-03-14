// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsData.h"

#include "Rigs/RigPhysics.h"
#include "Rigs/RigHierarchyDefines.h"
#include "Rigs/RigHierarchyComponents.h"

#include "RigPhysicsSolverComponent.generated.h"

// A solver coordinates the physical movement of bodies
USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsSolverComponent : public FRigBaseComponent
{
public:

	GENERATED_BODY()
	DECLARE_RIG_COMPONENT_METHODS(FRigPhysicsSolverComponent)

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsSolverSettings SolverSettings;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsSimulationSpaceSettings SimulationSpaceSettings;

	virtual void Save(FArchive& Ar) override;
	virtual void Load(FArchive& Ar) override;

#if WITH_EDITOR
	virtual const FSlateIcon& GetIconForUI() const override;
#endif

	virtual void OnAddedToHierarchy(URigHierarchy* InHierarchy, URigHierarchyController* InController) override;

	virtual FName GetDefaultComponentName() const override { return GetDefaultName(); }

	static FName GetDefaultName() { return TEXT("PhysicsSolver"); }

};

