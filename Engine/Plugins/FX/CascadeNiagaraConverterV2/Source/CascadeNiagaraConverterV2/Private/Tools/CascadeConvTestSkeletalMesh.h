// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

class USkeletalMesh;

namespace CascadeConvTestSkeletalMesh
{
	/**
	 * Builds a transient skeletal mesh for comparing mesh-driven emitters: a root bone plus one bone per BoneNames entry,
	 * each at its own offset and yaw so placement exercises rotation, a socket per SocketNames entry with its own relative
	 * offset and rotation, and a small grid skinned to the root so vertex and surface sampling have something to read.
	 */
	USkeletalMesh* Create(TConstArrayView<FName> BoneNames, TConstArrayView<FName> SocketNames);
}
