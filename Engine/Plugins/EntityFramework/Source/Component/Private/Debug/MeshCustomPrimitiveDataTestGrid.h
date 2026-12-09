// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "Containers/UnrealString.h"

class UMaterial;
class UMaterialInterface;

namespace UE::SceneGraphDebug
{

/**
 * The contract the custom primitive data test grid needs from its material: a vector parameter bound to custom
 * primitive data slot 0, plus the Nanite and instanced-static-mesh usages the grid's meshes render through.
 * Returns false and names every unmet part in OutFailureReason, which is empty on success.
 *
 * Editor builds author the grid material in code while cooked builds load a project asset; this contract is the
 * only thing keeping the two interchangeable.
 */
bool ValidateTestGridMaterialContract(const UMaterialInterface& Material, FString& OutFailureReason);

#if WITH_EDITOR
/** Authors the transient material the test grid falls back to when no material path and no project cvar are set. */
UMaterial* BuildCustomPrimitiveDataDebugMaterial();
#endif // WITH_EDITOR

} // namespace UE::SceneGraphDebug

#endif // !UE_BUILD_SHIPPING
