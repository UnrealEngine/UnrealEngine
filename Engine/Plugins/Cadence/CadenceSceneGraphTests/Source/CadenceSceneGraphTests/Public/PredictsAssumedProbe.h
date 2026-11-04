// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Component.h"

#include "Tests.predicts_assumed_probe.gen.h"

namespace verse
{

/** The probe of the assumed-correction specs: its Verse side changes state on the client alone when told to, and asks here which side a run is. */
class predicts_assumed_probe : public component
{
	PREDICTS_ASSUMED_PROBE_BODY();

public:
	bool IsClientRun();
};

} // namespace verse
