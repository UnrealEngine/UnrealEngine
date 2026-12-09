// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"

#include "Tests.predicts_timeout_probe.gen.h"

namespace verse
{

/** The probe of the misprediction-timeout and predicts-budget specs: its Verse side changes state on the client alone when told to, asks here which side a run is, and burns a set cost per client run. */
class predicts_timeout_probe : public component
{
	PREDICTS_TIMEOUT_PROBE_BODY();

public:
	bool IsClientRun();
	void Burn(int64 Microseconds);
	bool ClientSeesTarget();
	/** What every client run's ClientSeesTarget answers; the var-seed spec sets it. */
	static bool bClientSeesTarget;
	bool ClientBumpsUnasked();
	/** The client probe whose runs answer ClientBumpsUnasked with true, null for none; the misprediction-timeout spec sets it. Compared, never read through. */
	static const predicts_timeout_probe* UnaskedBumper;
};

} // namespace verse
