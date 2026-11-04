// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsAssumedProbe.h"

#include "IVersePredictsModule.h"

#include "Tests.predicts_assumed_probe.gen.ipp"

namespace verse
{

bool predicts_assumed_probe::IsClientRun()
{
	return VersePredicts().IsRunningInClientPredictsContext();
}

} // namespace verse
