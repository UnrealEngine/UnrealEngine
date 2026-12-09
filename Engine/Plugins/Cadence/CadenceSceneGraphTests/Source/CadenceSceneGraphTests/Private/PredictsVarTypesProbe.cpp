// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
