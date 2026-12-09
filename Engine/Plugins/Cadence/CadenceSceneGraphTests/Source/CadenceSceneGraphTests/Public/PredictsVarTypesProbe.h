// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"

#include "Tests.predicts_var_types_probe.gen.h"

namespace verse
{

/** The probe of the var-type specs: its Verse side changes its <predicts> object references and options on the client alone when told to, and asks here which side a run is. */
class predicts_var_types_probe : public component
{
	PREDICTS_VAR_TYPES_PROBE_BODY();

public:
	bool IsClientRun();
};

} // namespace verse
