// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "ChaosRigidPhysicsAsync/Dataflow/RigidPhysicsAsyncDataflowNodes.h"

class FChaosRigidPhysicsAsyncModule : public FDefaultModuleImpl
{
public:
	virtual void StartupModule() override
	{
		RegisterRigidPhysicsAsyncDataflowSimulationNodes();
	}
	virtual void ShutdownModule() override
	{
	}
};
IMPLEMENT_MODULE(FChaosRigidPhysicsAsyncModule, ChaosRigidPhysicsAsync)