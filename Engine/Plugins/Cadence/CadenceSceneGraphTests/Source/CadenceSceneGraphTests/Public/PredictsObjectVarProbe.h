// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Component.h"
#include "Entity.h"
#include "Templates/NonNullPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "Tests.predicts_object_var_probe.gen.h"
#include "Tests.predicts_object_var_stable_entity.gen.h"

namespace verse
{

/** An entity whose name is stable for networking, as an entity placed in a level has: a client keeps its own instance, which stays a valid object once the server removed the entity from the scene. */
class predicts_object_var_stable_entity : public entity
{
	PREDICTS_OBJECT_VAR_STABLE_ENTITY_BODY();

public:
	virtual bool IsNameStableForNetworking() const override
	{
		return true;
	}
};

/** The probe of the object-var specs: its Verse side points a <predicts> object reference at another object on the client alone when told to, and asks here which side a run is. It counts here, by the answer, the runs that asked whether the entity its EntityTarget var references is in the scene. */
class predicts_object_var_probe : public component
{
	PREDICTS_OBJECT_VAR_PROBE_BODY();

public:
	bool IsClientRun();
	void NoteEntityInScene(TNonNullPtr<entity> Referenced);
	void NoteEntityOutOfScene(TNonNullPtr<entity> Referenced);

	/** Runs of this instance's handler that found the entity EntityTarget references in the scene, and out of it: the server's runs on the server's probe, a client's speculative ones, forward or replayed, on that client's. */
	int32 EntityInSceneRuns = 0;
	int32 EntityOutOfSceneRuns = 0;
	/** Those of the runs above, of either answer, that a client made while it replayed a frame. */
	int32 EntityReplayedRuns = 0;
	/** The entity the newest of those runs asked about. */
	TWeakObjectPtr<entity> LastEntityAsked;

private:
	/** What a run that asked records, whatever the answer. */
	void NoteEntityAsked(TNonNullPtr<entity> Referenced);
};

} // namespace verse
