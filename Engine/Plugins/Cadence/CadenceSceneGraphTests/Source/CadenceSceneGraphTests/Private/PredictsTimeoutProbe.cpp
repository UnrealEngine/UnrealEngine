// Copyright Epic Games, Inc. All Rights Reserved.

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

void predicts_timeout_probe::Burn(int64 Microseconds)
{
	const double Until = FPlatformTime::Seconds() + static_cast<double>(Microseconds) * 1e-6;
	while (FPlatformTime::Seconds() < Until)
	{
	}
}

} // namespace verse
