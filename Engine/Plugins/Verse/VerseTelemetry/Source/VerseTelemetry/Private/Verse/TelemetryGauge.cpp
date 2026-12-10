// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/TelemetryGauge.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryScope.h"
#include "VerseTelemetrySubmit.h"
#include "Telemetry.telemetry_gauge.gen.ipp"

namespace verse
{
	verse::string telemetry_gauge::Submit(TNonNullPtr<verse::telemetry_scope> Scope, double Value,
		TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>> const& Attributes) const
	{
		using namespace UE::VerseTelemetry::Private;

		FVerseTelemetryRecord Record = MakeRecord(EVerseTelemetryInstrument::Gauge, Channel, *Scope, Attributes);
		Record.Value.Emplace<double>(Value);

		return SubmitRecord(MoveTemp(Record));
	}
}
