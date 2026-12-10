// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Math/Transform.h"

#include "MassRenderTransformFragments.generated.h"

/**
 * World transform a mesh is rendered at in place of the entity's render pose.
 * It is the mesh's alone: nothing else on the entity follows it, and FTransformFragment stays the simulated pose.
 * Present only while the mesh has an override.
 * A change is followed by a UE::Mass::Signals::RenderTransformChanged signal.
 */
USTRUCT()
struct FMassMeshRenderTransformOverrideFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = Debug)
	FTransform Transform;
};
