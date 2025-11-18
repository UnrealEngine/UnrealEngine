// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_DrawDebugLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_DrawDebugLibrary)

FRigVMFunction_MakeNullDebugDrawer_Execute()
{
	Drawer = UDrawDebugLibrary::MakeNullDebugDrawer();
}

FRigVMFunction_MakeDebugDrawer_Execute()
{
	Drawer = UDrawDebugLibrary::MakeRigVMDebugDrawer(ExecuteContext.GetDrawInterface());
}

FRigVMFunction_MakeVisualLoggerDebugDrawer_Execute()
{
	Drawer = UDrawDebugLibrary::MakeVisualLoggerDebugDrawer(ExecuteContext.GetOwningObject(), Category, Verbosity, bDrawToScene, bDrawToSceneWhileRecording);
}

FRigVMFunction_MakeMergedDebugDrawer_Execute()
{
	Drawer = UDrawDebugLibrary::MakeMergedDebugDrawerArrayView(Drawers);
}

FRigUnit_DrawDebugLine_Execute()
{
    UDrawDebugLibrary::DrawDebugLine(Drawer, StartLocation, EndLocation, LineStyle, bDepthTest);
}

FRigUnit_DrawDebugLocation_Execute()
{
	UDrawDebugLibrary::DrawDebugLocation(Drawer, Location, LineStyle, bDepthTest, DrawRadius, Segments);
}

FRigUnit_DrawDebugVelocity_Execute()
{
	UDrawDebugLibrary::DrawDebugVelocity(Drawer, Location, Velocity, LineStyle, bDepthTest, DrawVelocityLineScale);
}

FRigUnit_DrawDebugTransformTrajectory_Execute()
{
	UDrawDebugLibrary::DrawDebugTransformTrajectory(Drawer, TransformTrajectory, LineStyle, bDepthTest, Radius, VerticalOffset);
}

FRigUnit_DrawDebugString_Execute()
{
	UDrawDebugLibrary::DrawDebugString(Drawer, String, Location, Rotation, LineStyle, bDepthTest, Settings);
}

FRigUnit_DrawDebugName_Execute()
{
	UDrawDebugLibrary::DrawDebugName(Drawer, Name, Location, Rotation, LineStyle, bDepthTest, Settings);
}
