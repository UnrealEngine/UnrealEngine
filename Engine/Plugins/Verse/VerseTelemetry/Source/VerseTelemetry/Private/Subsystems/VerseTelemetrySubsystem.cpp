// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/VerseTelemetrySubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "OpenTelemetry/OTelJsonUtils.h"
#include "Session/VerseSession.h"
#include "Settings/VerseTelemetrySettings.h"
#include "VerseTelemetryFileSink.h"
#include "VerseTelemetryLogging.h"

namespace UE::VerseTelemetry::Private
{
	const TCHAR* const SessionEnvironmentAttributeKey = TEXT("session.environment");
}

void UVerseTelemetrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	TArray<UClass*> SinkClasses;
	for (const TSoftClassPtr<UVerseTelemetrySink>& SinkClassPtr : GetDefault<UVerseTelemetrySettings>()->Sinks)
	{
		if (SinkClassPtr.IsNull())
		{
			continue;
		}

		UClass* SinkClass = SinkClassPtr.LoadSynchronous();
		if (!SinkClass || SinkClass->HasAnyClassFlags(CLASS_Abstract))
		{
			UE_LOGF(LogVerseTelemetry, Warning, "Verse telemetry sink class %ls could not be loaded or is abstract, so it will not be used.", *SinkClassPtr.ToString());
			continue;
		}

		SinkClasses.AddUnique(SinkClass);
	}

	FString UnusedFilename;
	if (FParse::Value(FCommandLine::Get(), TEXT("VerseTelemetryFile="), UnusedFilename) || FParse::Param(FCommandLine::Get(), TEXT("VerseTelemetryFile")))
	{
		SinkClasses.AddUnique(UVerseTelemetryFileSink::StaticClass());
	}

	for (UClass* SinkClass : SinkClasses)
	{
		AddSink(NewObject<UVerseTelemetrySink>(this, SinkClass));
	}
}

void UVerseTelemetrySubsystem::Deinitialize()
{
	for (UVerseTelemetrySink* Sink : Sinks)
	{
		Sink->Deinitialize();
	}
	
	Sinks.Reset();

	Super::Deinitialize();
}

void UVerseTelemetrySubsystem::RecordTelemetry(const FVerseTelemetryRecord& Record)
{
	// Warned here rather than at startup, as sinks can be added at runtime and a process that records nothing needs none
	if (Sinks.IsEmpty() && !bHasWarnedNoSinks)
	{
		bHasWarnedNoSinks = true;
		UE_LOGF(LogVerseTelemetry, Warning,
			"No Verse telemetry sinks are configured in the Verse Telemetry project settings or were added at runtime, so Verse telemetry is not being recorded.");
	}

	for (UVerseTelemetrySink* Sink : Sinks)
	{
		Sink->RecordTelemetry(Record);
	}
}

void UVerseTelemetrySubsystem::AddSink(TNotNull<UVerseTelemetrySink*> Sink)
{
	UVerseTelemetrySink* const SinkObject = Sink;
	if (Sinks.Contains(SinkObject))
	{
		return;
	}

	SinkObject->Initialize();
	Sinks.Add(SinkObject);
}

void UVerseTelemetrySubsystem::RemoveSink(TNotNull<UVerseTelemetrySink*> Sink)
{
	UVerseTelemetrySink* const SinkObject = Sink;
	if (Sinks.Remove(SinkObject) > 0)
	{
		SinkObject->Deinitialize();
	}
}

void UVerseTelemetrySubsystem::SetResourceAttribute(const FString& Key, const FVerseTelemetryAttributeValue& Value)
{
	if (Key.Equals(UE::OpenTelemetry::ServiceNameAttributeKey, ESearchCase::CaseSensitive))
	{
		UE_LOGF(LogVerseTelemetry, Warning, "The %ls resource attribute can't be set directly. Use SetOverrideServiceName instead.", *Key);
		return;
	}

	TSharedRef<TArray<FVerseTelemetryAttribute>> NewAttributes = MakeShared<TArray<FVerseTelemetryAttribute>>(*ResourceAttributes);
	if (FVerseTelemetryAttribute* Existing = NewAttributes->FindByPredicate([&Key](const FVerseTelemetryAttribute& Attribute)
	{
		return Attribute.Key.Equals(Key, ESearchCase::CaseSensitive);
	}))
	{
		Existing->Value = Value;
	}
	else
	{
		NewAttributes->Add({ Key, Value });
	}

	ResourceAttributes = MoveTemp(NewAttributes);
}

void UVerseTelemetrySubsystem::UpdateSessionEnvironmentAttribute()
{
	using namespace UE::VerseTelemetry::Private;

	const TOptional<Esession_environment> Environment = verse::session::TryGetEnvironment();
	if (!Environment.IsSet())
	{
		return;
	}

	const TCHAR* EnvironmentName = nullptr;
	switch (Environment.GetValue())
	{
	case Esession_environment::Edit:
		EnvironmentName = TEXT("edit");
		break;
	case Esession_environment::Private:
		EnvironmentName = TEXT("private");
		break;
	case Esession_environment::Live:
		EnvironmentName = TEXT("live");
		break;
	default:
		return;
	}

	// Runs for every record, so the attributes are only replaced when the environment changes or a caller cleared them
	const FVerseTelemetryAttribute* Existing = ResourceAttributes->FindByPredicate([](const FVerseTelemetryAttribute& Attribute)
	{
		return Attribute.Key.Equals(SessionEnvironmentAttributeKey, ESearchCase::CaseSensitive);
	});
	const FString* ExistingName = Existing ? Existing->Value.TryGet<FString>() : nullptr;
	if (ExistingName && ExistingName->Equals(EnvironmentName, ESearchCase::CaseSensitive))
	{
		return;
	}

	SetResourceAttribute(SessionEnvironmentAttributeKey, FVerseTelemetryAttributeValue(TInPlaceType<FString>(), EnvironmentName));
}

void UVerseTelemetrySubsystem::ClearResourceAttributes()
{
	ResourceAttributes = MakeShared<TArray<FVerseTelemetryAttribute>>();
}

void UVerseTelemetrySubsystem::Flush()
{
	for (UVerseTelemetrySink* Sink : Sinks)
	{
		Sink->Flush();
	}
}

void UVerseTelemetrySubsystem::BeginSession(FStringView SessionId)
{
	for (UVerseTelemetrySink* Sink : Sinks)
	{
		Sink->BeginSession(SessionId);
	}
}

void UVerseTelemetrySubsystem::EndSession()
{
	for (UVerseTelemetrySink* Sink : Sinks)
	{
		Sink->EndSession();
	}
}
