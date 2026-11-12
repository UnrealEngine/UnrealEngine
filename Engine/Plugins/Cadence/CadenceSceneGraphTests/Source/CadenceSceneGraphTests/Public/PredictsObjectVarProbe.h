// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Component.h"

#include "Tests.predicts_object_var_probe.gen.h"

namespace verse
{

/** The probe of the object-var specs: its Verse side points a <predicts> object reference at another object on the client alone when told to, and asks here which side a run is. */
class predicts_object_var_probe : public component
{
	PREDICTS_OBJECT_VAR_PROBE_BODY();

public:
	bool IsClientRun();
};

} // namespace verse
