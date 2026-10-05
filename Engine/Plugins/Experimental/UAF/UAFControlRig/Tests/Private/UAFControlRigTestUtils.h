// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Graph/UAFSystemOutputComponent.h"

class USkeletalMeshComponent;

namespace UE::UAF::Tests
{
	/**
	 * FUAFControlRigNodeTests
	 *
	 * Reaches the private state that a Control Rig node reads from its host.
	 *
	 * FUAFSystemOutputComponent befriends this type by name, so it lives in one header that every Control
	 * Rig test includes. Declaring it per test file would need a friend entry for each.
	 */
	struct FUAFControlRigNodeTests
	{
		static void SetSkeletalMeshComponent(FUAFSystemOutputComponent& OutputComponent, USkeletalMeshComponent* MeshComponent)
		{
			OutputComponent.MeshComponent = MeshComponent;
		}
	};
}
