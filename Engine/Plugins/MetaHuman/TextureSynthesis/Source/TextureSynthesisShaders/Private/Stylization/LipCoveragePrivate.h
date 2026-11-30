// Copyright Epic Games, Inc. All Rights Reserved.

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
