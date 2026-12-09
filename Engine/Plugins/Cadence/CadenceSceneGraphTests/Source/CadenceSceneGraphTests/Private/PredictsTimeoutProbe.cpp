// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PredictsTimeoutProbe.h"

#include "HAL/PlatformTime.h"
#include "IVersePredictsModule.h"

#include "Tests.predicts_timeout_probe.gen.ipp"

namespace verse
{

bool predicts_timeout_probe::bClientSeesTarget = false;

bool predicts_timeout_probe::IsClientRun()
{
	return VersePredicts().IsRunningInClientPredictsContext();
}

bool predicts_timeout_probe::ClientSeesTarget()
{
	return bClientSeesTarget;
}

const predicts_timeout_probe* predicts_timeout_probe::UnaskedBumper = nullptr;

bool predicts_timeout_probe::ClientBumpsUnasked()
{
	return UnaskedBumper == this;
}

void predicts_timeout_probe::Burn(int64 Microseconds)
{
	const double Until = FPlatformTime::Seconds() + static_cast<double>(Microseconds) * 1e-6;
	while (FPlatformTime::Seconds() < Until)
	{
	}
}

} // namespace verse
