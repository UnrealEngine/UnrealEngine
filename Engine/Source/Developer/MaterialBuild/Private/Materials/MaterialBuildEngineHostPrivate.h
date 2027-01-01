// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/UnrealString.h"

class UMaterial;

namespace UE::MaterialBuild::Private
{

// Whether a host is installed, which Engine does. Without one, the load steps that need Engine do nothing.
bool HasEngineHost();

// Returns why Material can't be built without the Substrate load steps of Engine, or an empty string when it doesn't need them.
FString GetMissingSubstrateStepsError(const UMaterial& Material);

} // namespace UE::MaterialBuild::Private

#endif // WITH_EDITOR
