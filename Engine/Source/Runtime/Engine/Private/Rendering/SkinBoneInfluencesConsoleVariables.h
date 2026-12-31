// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/IConsoleManager.h"

namespace UE::SkinBoneInfluences::Private
{

/**
 * r.GPUSkin.UnlimitedBoneInfluences and r.GPUSkin.UnlimitedBoneInfluencesThreshold, for code that needs the values of another
 * platform. The values of this process are in FUnlimitedBoneInfluencesSettings.
 */
extern FAutoConsoleVariableRef CVarUnlimitedBoneInfluences;
extern FAutoConsoleVariableRef CVarUnlimitedBoneInfluencesThreshold;

} // namespace UE::SkinBoneInfluences::Private
