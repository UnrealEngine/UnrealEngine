// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsVarTypesProbe.h"

#include "IVersePredictsModule.h"

#include "Tests.predicts_var_types_probe.gen.ipp"

namespace verse
{

bool predicts_var_types_probe::IsClientRun()
{
	return VersePredicts().IsRunningInClientPredictsContext();
}

} // namespace verse
