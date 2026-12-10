// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stylization/LipCoverage.h"

/**
 * Module-internal wait for the default lip coverage load; not exported.
 */
namespace UE::TextureSynthesis::Stylization
{
/** Waits until the task of StartDefaultLipCoverageLoad, if one was started, has completed. Game thread. */
void WaitForDefaultLipCoverageLoad();
}
