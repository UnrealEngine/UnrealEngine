// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTelemetrySubmit.h"
#include "Containers/VersePath.h"
#include "Engine/Engine.h"
#include "Misc/Guid.h"
#include "OpenTelemetry/OTelJsonUtils.h"
#include "OpenTelemetry/OTelTimeUtils.h"
#include "Subsystems/VerseTelemetrySubsystem.h"
#include "UObject/Class.h"
#include "Verse/TelemetryAttribute.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryScope.h"
#include "VerseStm.h"
#include "VerseTelemetryLogging.h"

namespace UE::VerseTelemetry::Private
{
	// The Verse path of the channel class, falling back to the class name if it has no Verse path
	static FString GetInstrumentName(const verse::subtype<verse::telemetry_channel>& InChannel)
	{
		const UClass* ChannelClass = InChannel.AsUEClassChecked();
		if (UE::Core::FVersePath VersePath = ChannelClass->GetVersePath())
		{
			return MoveTemp(VersePath).ToString();
		}

		return ChannelClass->GetName();
	}

	// Verse attributes carry their value as a string, tagged with the type it was converted from
	static FVerseTelemetryAttribute MakeAttribute(const verse::telemetry_attribute& InAttribute)
	{
		FVerseTelemetryAttribute Result;
		Result.Key = VerseStringToFString(InAttribute.Key.Get());

		FString ValueAsFString = VerseStringToFString(InAttribute.Value.Get());
		switch (InAttribute.Kind.Get())
		{
		case Etelemetry_attribute_kind::IntKind:
			Result.Value.Emplace<int64>(FCString::Atoi64(*ValueAsFString));
			break;

		case Etelemetry_attribute_kind::FloatKind:
			Result.Value.Emplace<double>(FCString::Atod(*ValueAsFString));
			break;

		// telemetry_attribute_kind is an open enum, so kinds added later still produce a well-formed value
		case Etelemetry_attribute_kind::StringKind:
		default:
			Result.Value.Emplace<FString>(MoveTemp(ValueAsFString));
			break;
		}

		return Result;
	}

	FVerseTelemetryRecord MakeRecord(
		EVerseTelemetryInstrument Instrument,
		const verse::subtype<verse::telemetry_channel>& Channel,
		const verse::telemetry_scope& Scope,
		const TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>>& Attributes)
	{
		FVerseTelemetryRecord Record;
		Record.Instrument = Instrument;
		Record.InstrumentName = GetInstrumentName(Channel);
		Record.TimeUnixNano = UE::OpenTelemetry::DateTimeNowToUnixNano();
		Record.ScopeKind = VerseStringToFString(Scope.Kind.Get());
		Record.ScopeId = VerseStringToFString(Scope.Id.Get());
		Record.ServiceName = UE::OpenTelemetry::ResolveServiceName();
		if (GEngine)
		{
			if (UVerseTelemetrySubsystem* TelemetrySubsystem = GEngine->GetEngineSubsystem<UVerseTelemetrySubsystem>())
			{
				TelemetrySubsystem->UpdateSessionEnvironmentAttribute();
				Record.ResourceAttributes = TelemetrySubsystem->GetResourceAttributes();
			}
		}
		Record.InstrumentationScopeName = UE::OpenTelemetry::ResolveInstrumentationScopeName();

		if (Attributes.IsSet())
		{
			Record.Attributes.Reserve(Attributes->Num());
			for (const TNonNullPtr<verse::telemetry_attribute>& Attribute : *Attributes)
			{
				FVerseTelemetryAttribute RecordAttribute = MakeAttribute(*Attribute);
				if (UE::OpenTelemetry::IsReservedAttributeKey(RecordAttribute.Key))
				{
					UE_LOGF(LogVerseTelemetry, Warning,
						"%ls was given an attribute with the reserved key %ls, so the attribute was left out of its telemetry.",
						*Record.InstrumentName, *RecordAttribute.Key);
				}
				Record.Attributes.Add(MoveTemp(RecordAttribute));
			}
		}

		return Record;
	}

	verse::string SubmitRecord(FVerseTelemetryRecord&& Record)
	{
		FUtf8String JsonString = UE::OpenTelemetry::ToOtlpJson(Record);

		::Verse::Stm::OnCommit([Record = MoveTemp(Record)]() mutable
		{
			// Assigned outside the transaction, as some platforms' GUID sources aren't safe to call from inside one,
			// and before dispatch so every sink writes the same id
			if (Record.Instrument == EVerseTelemetryInstrument::Event)
			{
				Record.LogRecordUid = FGuid::NewGuid();
			}

			DispatchToSinks(Record);
		});

		return FUtf8StringViewToVerseString(JsonString);
	}

	void DispatchToSinks(const FVerseTelemetryRecord& Record)
	{
		if (GEngine)
		{
			if (UVerseTelemetrySubsystem* TelemetrySubsystem = GEngine->GetEngineSubsystem<UVerseTelemetrySubsystem>())
			{
				TelemetrySubsystem->RecordTelemetry(Record);
			}
		}
	}
}
