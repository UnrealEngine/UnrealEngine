// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigPhysicsModule.h"

#define LOCTEXT_NAMESPACE "FControlRigPhysicsModule"

DEFINE_LOG_CATEGORY(LogControlRigPhysics);

//======================================================================================================================
void FControlRigPhysicsModule::StartupModule()
{
}

//======================================================================================================================
void FControlRigPhysicsModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FControlRigPhysicsModule, ControlRigPhysics)

TAutoConsoleVariable<bool> CVarControlRigPhysicsAutomaticallySetSolver(TEXT("ControlRig.Physics.AutomaticallySetSolver"), false, TEXT("if this is set to true component and nodes will pick the solver automatically."));
