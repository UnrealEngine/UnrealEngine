// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidShapeInstance.h"
#include "Physics/Experimental/ChaosInterfaceUtils.h"
#include "RigidPhysics/RigidLog.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FRigidShapeInstance::FRigidShapeInstance()
		: PerShapeData(nullptr)
	{
	}

	FRigidShapeInstance::FRigidShapeInstance(Chaos::FPerShapeData* InPerShapeData)
		: PerShapeData(InPerShapeData)
	{
	}

	FRigidShapeInstance::~FRigidShapeInstance()
	{
	}

	Chaos::FPerShapeData* FRigidShapeInstance::GetPerShapeData() const
	{
		return PerShapeData;
	}

	Chaos::FConstImplicitObjectPtr FRigidShapeInstance::GetImplicitObject() const
	{
		if (PerShapeData != nullptr)
		{
			return PerShapeData->GetGeometry();
		}
		return Chaos::FConstImplicitObjectPtr();
	}

}

#endif // UE_RIGIDPHYSICS_API_ENABLED