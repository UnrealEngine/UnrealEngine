// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsObjectVarProbe.h"

#include "IVersePredictsModule.h"
#include "WorldTickDriver.h"

#include "Tests.predicts_object_var_probe.gen.ipp"
#include "Tests.predicts_object_var_stable_entity.gen.ipp"

namespace verse
{

bool predicts_object_var_probe::IsClientRun()
{
	return VersePredicts().IsRunningInClientPredictsContext();
}

void predicts_object_var_probe::NoteEntityInScene(TNonNullPtr<entity> Referenced)
{
	++EntityInSceneRuns;
	NoteEntityAsked(Referenced);
}

void predicts_object_var_probe::NoteEntityOutOfScene(TNonNullPtr<entity> Referenced)
{
	++EntityOutOfSceneRuns;
	NoteEntityAsked(Referenced);
}

void predicts_object_var_probe::NoteEntityAsked(TNonNullPtr<entity> Referenced)
{
	LastEntityAsked = Referenced.Get();
	if (UE::WorldTickDriver::IsResimulatingFrame(GetWorld()))
	{
		++EntityReplayedRuns;
	}
}

} // namespace verse
