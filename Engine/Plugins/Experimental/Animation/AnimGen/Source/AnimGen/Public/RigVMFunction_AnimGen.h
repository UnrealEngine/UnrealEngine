// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigVMCore/RigVMStruct.h"
#include "RigVMFunctions/RigVMFunctionDefines.h"

#include "Animation/TrajectoryTypes.h"
#include "AnimGenControl.h"

#include "RigVMFunction_AnimGen.generated.h"

#define UE_API ANIMGEN_API

/** Simple Object Representing a Name and Control Element Pair. */
USTRUCT(BlueprintType)
struct FAnimGenNamedControlElement
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Entry")
	FName Name;

	UPROPERTY(VisibleAnywhere, Category = "Entry")
	FAnimGenControlObjectElement Element;
};

/*
 * The base class for all AnimGen Nodes
 */
USTRUCT(meta=(Abstract, Category = "AnimGen|Experimental", NodeColor = "0.05 0.25 0.05", DocumentationPolicy="Strict", TemplateName = "AnimGen"))
struct FRigVMFunction_AnimGenBase : public FRigVMStruct
{
	GENERATED_BODY()
};

/*
 * Base class for all AnimGen rig units
 */
USTRUCT(meta = (Abstract, ExecuteContext = "FRigVMExecuteContext", Category = "AnimGen|Experimental", NodeColor = "0.05 0.25 0.05", DocumentationPolicy = "Strict"))
struct FRigUnit_AnimGenBase : public FRigVMStruct
{
	GENERATED_BODY()

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

/** Construct a new Control Object */
USTRUCT(meta = (DisplayName = "Make Control Object"))
struct FRigVMFunction_MakeControlObject : public FRigUnit_AnimGenBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Output Control Object
	UPROPERTY(meta = (Output))
	FAnimGenControlObject Result;
};

/** Construct a Trajectory Control from a Transform Trajectory */
USTRUCT(meta=(DisplayName="Make Trajectory Control"))
struct FRigVMFunction_MakeTrajectoryControl : public FRigVMFunction_AnimGenBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Control Object
	UPROPERTY(meta = (Input, Output))
	FAnimGenControlObject Object;

	// Input Transform Trajectory
	UPROPERTY(meta = (Input))
	FTransformTrajectory TransformTrajectory;

	// Relative Transform
	UPROPERTY(meta = (Input))
	FTransform RelativeTransform;

	// Number of samples to take from the Trajectory
	UPROPERTY(meta = (Input))
	int32 SampleNum = 4;

	// Time in the future to look for the trajectory
	UPROPERTY(meta = (Input))
	float FutureTime = 1.0f;

	// Time in the past for the trajectory
	UPROPERTY(meta = (Input))
	float PastTime = 0.0f;

	// Local forward vector of the trajectory
	UPROPERTY(meta = (Input))
	FVector ForwardVector = FVector(0,1,0);

	// Tag for the control
	UPROPERTY(meta = (Input))
	FName Tag = TEXT("TrajectoryControl");

	// Output Element
	UPROPERTY(meta = (Output))
	FAnimGenControlObjectElement Result;
};

/** Construct a Struct Control from the given named elements */
USTRUCT(meta = (DisplayName = "Make Struct Control"))
struct FRigVMFunction_MakeStructControl : public FRigVMFunction_AnimGenBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Control Object
	UPROPERTY(meta = (Input, Output))
	FAnimGenControlObject Object;

	// Struct Elements
	UPROPERTY(meta = (Input))
	TArray<FAnimGenNamedControlElement> Elements;

	// Tag for the control
	UPROPERTY(meta = (Input))
	FName Tag = TEXT("StructControl");

	// Output Element
	UPROPERTY(meta = (Output))
	FAnimGenControlObjectElement Result;
};

/** Construct a Named Inclusive Discrete Control from the given elements */
USTRUCT(meta = (DisplayName = "Make Named Inclusive Discrete Control"))
struct FRigVMFunction_MakeNamedInclusiveDiscreteControl : public FRigVMFunction_AnimGenBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Control Object
	UPROPERTY(meta = (Input, Output))
	FAnimGenControlObject Object;

	// Discrete Elements
	UPROPERTY(meta = (Input))
	TArray<FName> Elements;

	// Tag for the control
	UPROPERTY(meta = (Input))
	FName Tag = TEXT("NamedInclusiveDiscreteControl");

	// Output Element
	UPROPERTY(meta = (Output))
	FAnimGenControlObjectElement Result;
};

/** Construct a Control input for the Trajectory Following Behavior */
USTRUCT(meta = (DisplayName = "Make Trajectory Follow Behavior Control"))
struct FRigVMFunction_MakeTrajectoryFollowBehaviorControl : public FRigVMFunction_AnimGenBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Control Object
	UPROPERTY(meta = (Input, Output))
	FAnimGenControlObject Object;

	// Input Transform Trajectory
	UPROPERTY(meta = (Input))
	FTransformTrajectory TransformTrajectory;

	// Relative Transform
	UPROPERTY(meta = (Input))
	FTransform RootBoneTransform;

	// Desired Tags
	UPROPERTY(meta = (Input))
	TArray<FName> DesiredTags;

	// Number of samples to take from the Trajectory
	UPROPERTY(meta = (Input))
	int32 TrajectorySampleNum = 4;

	// Time in the future to look for the trajectory
	UPROPERTY(meta = (Input))
	float TrajectoryFutureTime = 1.0f;

	// Time in the past for the trajectory
	UPROPERTY(meta = (Input))
	float TrajectoryPastTime = 0.0f;

	// Local forward vector of the trajectory
	UPROPERTY(meta = (Input))
	FVector TrajectoryForwardVector = FVector(0, 1, 0);

	// Output Element
	UPROPERTY(meta = (Output))
	FAnimGenControlObjectElement Result;
};

#undef UE_API