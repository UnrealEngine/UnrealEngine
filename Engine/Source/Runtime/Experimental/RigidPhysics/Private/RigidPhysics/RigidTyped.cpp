// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidTyped.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	IRigidTyped::IRigidTyped()
	{
	}

	IRigidTyped::~IRigidTyped()
	{
	}

	const FRigidTypeId& IRigidTyped::GetStaticTypeId()
	{
		static const TCHAR* StaticTypeName = TEXT("IRigidTyped");
		static FRigidTypeId StaticTypeId = FRigidTypeId(StaticTypeName, nullptr);
		return StaticTypeId;
	}

	const FRigidTypeId& IRigidTyped::GetTypeId() const
	{
		return IRigidTyped::GetStaticTypeId();
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED