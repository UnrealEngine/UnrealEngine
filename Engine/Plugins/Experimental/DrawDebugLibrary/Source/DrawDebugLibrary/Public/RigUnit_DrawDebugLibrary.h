// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DrawDebugLibrary.h"
#include "RigVMCore/RigVMStruct.h"
#include "Animation/TrajectoryTypes.h"

#include "RigUnit_DrawDebugLibrary.generated.h"

#define UE_API DRAWDEBUGLIBRARY_API

/*
 * The base class for all draw debug library functions
 */
USTRUCT(meta = (Abstract, Category = "Draw Debug Library", NodeColor = "0.83077 0.846873 0.049707", DocumentationPolicy = "Strict"))
struct FRigVMFunction_DrawDebugLibraryBase : public FRigVMStruct
{
	GENERATED_BODY()

	virtual void Execute() {};
};

/*
 * Base class for all draw debug library rig units
 */
USTRUCT(meta=(Abstract, ExecuteContext = "FRigVMExecuteContext", Category="Draw Debug Library", NodeColor = "0.83077 0.846873 0.049707", DocumentationPolicy = "Strict"))
struct FRigUnit_DrawDebugLibraryBase : public FRigVMStruct
{
	GENERATED_BODY()
};

// Makes a null debug drawer
USTRUCT(meta = (DisplayName = "Make Null Debug Drawer"))
struct FRigVMFunction_MakeNullDebugDrawer : public FRigVMFunction_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Output))
	FDebugDrawer Drawer;
};

// Makes a normal RigVM debug drawer
USTRUCT(meta = (DisplayName = "Make Debug Drawer"))
struct FRigVMFunction_MakeDebugDrawer : public FRigVMFunction_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Output))
	FDebugDrawer Drawer;
};

// Makes a debug drawer for the visual logger.
USTRUCT(meta = (DisplayName = "Make Visual Logger Debug Drawer"))
struct FRigVMFunction_MakeVisualLoggerDebugDrawer : public FRigVMFunction_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Output))
	FDebugDrawer Drawer;

	// Log Category
	UPROPERTY(meta = (Input))
	FName Category = TEXT("LogDrawDebugLibrary");

	// Log Verbosity
	UPROPERTY(meta = (Input))
	EDrawDebugLogVerbosity Verbosity = EDrawDebugLogVerbosity::Display;

	// If to draw to the scene also
	UPROPERTY(meta = (Input))
	bool bDrawToScene = true;

	// If to draw to the scene while recording
	UPROPERTY(meta = (Input))
	bool bDrawToSceneWhileRecording = true;
};

// Makes a merged debug drawer
USTRUCT(meta = (DisplayName = "Make Merged Debug Drawer"))
struct FRigVMFunction_MakeMergedDebugDrawer : public FRigVMFunction_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Output))
	FDebugDrawer Drawer;

	// Input Drawers
	UPROPERTY(meta = (Input))
	TArray<FDebugDrawer> Drawers;
};

// Debug Draws a line
USTRUCT(meta=(DisplayName="Draw Debug Line"))
struct FRigUnit_DrawDebugLine : public FRigUnit_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Input))
    FDebugDrawer Drawer;

	// Line Start Location
	UPROPERTY(meta = (Input))
    FVector StartLocation = FVector::ZeroVector;

	// Line End Location
	UPROPERTY(meta = (Input))
    FVector EndLocation = FVector::ZeroVector;

	// Line Style
	UPROPERTY(meta = (Input))
    FDrawDebugLineStyle LineStyle;

	// If to use depth testing while drawing
	UPROPERTY(meta = (Input))
    bool bDepthTest = true;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

// Debug Draw a sphere at the given location
USTRUCT(meta = (DisplayName = "Draw Debug Location"))
struct FRigUnit_DrawDebugLocation : public FRigUnit_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Input))
	FDebugDrawer Drawer;

	// Draw Location
	UPROPERTY(meta = (Input))
	FVector Location = FVector::ZeroVector;

	// Line Style
	UPROPERTY(meta = (Input))
	FDrawDebugLineStyle LineStyle;

	// If to use depth testing while drawing
	UPROPERTY(meta = (Input))
	bool bDepthTest = true;

	// Radius of the sphere to draw
	UPROPERTY(meta = (Input))
	float DrawRadius = 10.0f;

	// Number of segments in the sphere
	UPROPERTY(meta = (Input))
	int32 Segments = 8;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

//  Debug Draw a line at the given location scaled by the given velocity
USTRUCT(meta = (DisplayName = "Draw Debug Velocity"))
struct FRigUnit_DrawDebugVelocity : public FRigUnit_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Input))
	FDebugDrawer Drawer;

	// Draw Location
	UPROPERTY(meta = (Input))
	FVector Location = FVector::ZeroVector;

	// Velocity to draw
	UPROPERTY(meta = (Input))
	FVector Velocity = FVector::ZeroVector;

	// Line Style
	UPROPERTY(meta = (Input))
	FDrawDebugLineStyle LineStyle;

	// If to use depth testing while drawing
	UPROPERTY(meta = (Input))
	bool bDepthTest = true;

	// Scale of the line to draw
	UPROPERTY(meta = (Input))
	float DrawVelocityLineScale = 1.0f;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

// Debug Draws a transform trajectory
USTRUCT(meta = (DisplayName = "Draw Debug Transform Trajectory"))
struct FRigUnit_DrawDebugTransformTrajectory : public FRigUnit_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Input))
	FDebugDrawer Drawer;

	// Transform Trajectory
	UPROPERTY(meta = (Input))
	FTransformTrajectory TransformTrajectory;

	// Line Style
	UPROPERTY(meta = (Input))
	FDrawDebugLineStyle LineStyle;

	// If to use depth testing while drawing
	UPROPERTY(meta = (Input))
	bool bDepthTest = true;

	// Sample sphere radius
	UPROPERTY(meta = (Input, Units = "cm"))
	float Radius = 5.0f;

	// Vertical offset to apply to prevent clipping with ground plane
	UPROPERTY(meta = (Input, Units="cm"))
	float VerticalOffset = 2.0f;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

// Debug Draws a string 
USTRUCT(meta = (DisplayName = "Draw Debug String"))
struct FRigUnit_DrawDebugString : public FRigUnit_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Input))
	FDebugDrawer Drawer;

	// String to draw
	UPROPERTY(meta = (Input))
	FString String = TEXT("");

	// Draw Location
	UPROPERTY(meta = (Input))
	FVector Location = FVector::ZeroVector;

	// Draw Rotation
	UPROPERTY(meta = (Input))
	FRotator Rotation = FRotator::ZeroRotator;

	// Line Style
	UPROPERTY(meta = (Input))
	FDrawDebugLineStyle LineStyle;

	// If to use depth testing while drawing
	UPROPERTY(meta = (Input))
	bool bDepthTest = true;

	// String Settings
	UPROPERTY(meta = (Input))
	FDrawDebugStringSettings Settings;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

// Debug draws a name 
USTRUCT(meta = (DisplayName = "Draw Debug Name"))
struct FRigUnit_DrawDebugName : public FRigUnit_DrawDebugLibraryBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Debug Drawer
	UPROPERTY(meta = (Input))
	FDebugDrawer Drawer;

	// Name to draw
	UPROPERTY(meta = (Input))
	FName Name = NAME_None;

	// Draw Location
	UPROPERTY(meta = (Input))
	FVector Location = FVector::ZeroVector;

	// Draw Rotation
	UPROPERTY(meta = (Input))
	FRotator Rotation = FRotator::ZeroRotator;

	// Line Style
	UPROPERTY(meta = (Input))
	FDrawDebugLineStyle LineStyle;

	// If to use depth testing while drawing
	UPROPERTY(meta = (Input))
	bool bDepthTest = true;

	// String Settings
	UPROPERTY(meta = (Input))
	FDrawDebugStringSettings Settings;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FRigVMExecuteContext ExecuteContext;
};

#undef UE_API