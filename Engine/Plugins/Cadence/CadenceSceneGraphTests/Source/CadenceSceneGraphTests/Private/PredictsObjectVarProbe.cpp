// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsObjectVarProbe.h"

#include "IVersePredictsModule.h"

#include "Tests.predicts_object_var_probe.gen.ipp"

namespace verse
{

bool predicts_object_var_probe::IsClientRun()
{
	return VersePredicts().IsRunningInClientPredictsContext();
}

} // namespace verse
