// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class USkeletalMeshComponent;

/** Which mesh an adapter runs its system on. */
enum class EAnimParityMeshRole : uint8
{
	/** The pawn's visible mesh, which drives the world. */
	Owner,

	/** The hidden mesh the comparison adds. */
	Shadow,
};

/** What an adapter is given to set its system up. */
struct FAnimParitySetupContext
{
	USkeletalMeshComponent* Mesh = nullptr;

	/** The pawn's visible mesh. Equal to Mesh for the Owner role. */
	USkeletalMeshComponent* OwnerMesh = nullptr;

	EAnimParityMeshRole Role = EAnimParityMeshRole::Owner;
};
