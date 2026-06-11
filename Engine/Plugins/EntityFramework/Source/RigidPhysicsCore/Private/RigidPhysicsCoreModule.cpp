// Copyright Epic Games, Inc. All Rights Reserved.
#include "Modules/ModuleManager.h" 
#include "RigidPhysicsCore/Collision/CollisionChannel.h"

#include "RigidPhysicsCore.gen.h"
#include "RigidPhysicsCore.gen.ipp"


class FRigidPhysicsCoreModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
};

void FRigidPhysicsCoreModule::StartupModule()
{
}

IMPLEMENT_MODULE(FRigidPhysicsCoreModule, RigidPhysicsCore)


