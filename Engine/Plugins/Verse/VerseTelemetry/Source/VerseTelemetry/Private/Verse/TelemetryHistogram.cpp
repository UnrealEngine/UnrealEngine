// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/TelemetryHistogram.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryScope.h"
#include "VerseTelemetrySubmit.h"
#include "Telemetry.telemetry_histogram.gen.ipp"

namespace verse
{
	verse::string telemetry_histogram::Submit(TNonNullPtr<verse::telemetry_scope> Scope, double Value,
		TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>> const& Attributes) const
	{
		using namespace UE::VerseTelemetry::Private;

		FVerseTelemetryRecord Record = MakeRecord(EVerseTelemetryInstrument::Histogram, Channel, *Scope, Attributes);
		Record.Value.Emplace<double>(Value);

		return SubmitRecord(MoveTemp(Record));
	}
}
