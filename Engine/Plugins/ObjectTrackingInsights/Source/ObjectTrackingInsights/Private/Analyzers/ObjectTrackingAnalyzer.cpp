// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Analyzers/ObjectTrackingAnalyzer.h"

#include "HAL/LowLevelMemTracker.h"
#include "Model/ObjectTrackingProvider.h"
#include "ObjectTrackingInsightsLog.h"

FObjectTrackingAnalyzer::FObjectTrackingAnalyzer(TraceServices::IAnalysisSession& InSession, FObjectTrackingProvider& InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
}

void FObjectTrackingAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	FInterfaceBuilder& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_WorldInfo, "ObjectTracking", "WorldInfo");
	Builder.RouteEvent(RouteId_WorldEnd, "ObjectTracking", "WorldEnd");
	Builder.RouteEvent(RouteId_ObjectDescription, "ObjectTracking", "ObjectDescription");
	Builder.RouteEvent(RouteId_ObjectUpdate, "ObjectTracking", "ObjectUpdate");
	Builder.RouteEvent(RouteId_ObjectEvent, "ObjectTracking", "ObjectEvent");
	Builder.RouteEvent(RouteId_ObjectDeactivation, "ObjectTracking", "ObjectDeactivation");
	Builder.RouteEvent(RouteId_ObjectProperty, "ObjectTracking", "ObjectProperty");
}

bool FObjectTrackingAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FObjectTrackingAnalyzer"));

	TraceServices::FAnalysisSessionEditScope Scope(Session);

	const FEventData& EventData = Context.EventData;

	switch (RouteId)
	{
	case RouteId_WorldInfo:
	{
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");
		uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		FWideStringView MapName;
		EventData.GetString("MapName", MapName);
		uint8 NetMode = EventData.GetValue<uint8>("NetMode", 0);

		Provider.AppendWorldStart(WorldId, Session.StoreString(MapName), static_cast<EObjectTrackingNetMode>(NetMode), Context.EventTime.AsSeconds(Cycle));
		break;
	}

	case RouteId_WorldEnd:
	{
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");
		uint64 Cycle = EventData.GetValue<uint64>("Cycle");

		Provider.AppendWorldEnd(WorldId, Context.EventTime.AsSeconds(Cycle));
		break;
	}

	case RouteId_ObjectDescription:
	{
		uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");

		FWideStringView Name;
		EventData.GetString("Name", Name);

		FWideStringView Category;
		EventData.GetString("Category", Category);

		Provider.AppendObjectDescription(WorldId, ObjectId, Session.StoreString(Name), Session.StoreString(Category));
		break;
	}

	case RouteId_ObjectUpdate:
	{
		uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
		uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");

		TArrayView<const double> LocationArray = EventData.GetArrayView<double>("Location");
		if (LocationArray.Num() != 3)
		{
			UE_LOGF(LogObjectTrackingInsights, Warning, "Malformed ObjectUpdate event: expected 3 location values, got %d. Skipping.", LocationArray.Num());
			break;
		}
		FVector Location(LocationArray[0], LocationArray[1], LocationArray[2]);

		Provider.AppendObjectUpdate(WorldId, Context.EventTime.AsSeconds(Cycle), ObjectId, Location);
		break;
	}

	case RouteId_ObjectEvent:
	{
		uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
		uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");

		FWideStringView EventName;
		EventData.GetString("EventName", EventName);

		TArrayView<const double> LocationArray = EventData.GetArrayView<double>("Location");
		if (LocationArray.Num() != 3)
		{
			UE_LOGF(LogObjectTrackingInsights, Warning, "Malformed ObjectEvent event: expected 3 location values, got %d. Skipping.", LocationArray.Num());
			break;
		}
		FVector Location(LocationArray[0], LocationArray[1], LocationArray[2]);

		Provider.AppendObjectEvent(WorldId, Context.EventTime.AsSeconds(Cycle), ObjectId, Session.StoreString(EventName), Location);
		break;
	}

	case RouteId_ObjectDeactivation:
	{
		uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
		uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");

		Provider.AppendObjectDeactivation(WorldId, Context.EventTime.AsSeconds(Cycle), ObjectId);
		break;
	}

	case RouteId_ObjectProperty:
	{
		uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
		uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		uint64 WorldId = EventData.GetValue<uint64>("WorldId");

		FWideStringView Key;
		EventData.GetString("Key", Key);
		if (Key.IsEmpty())
		{
			UE_LOGF(LogObjectTrackingInsights, Warning, "Malformed ObjectProperty event: empty key. Skipping.");
			break;
		}

		FWideStringView Value;
		EventData.GetString("Value", Value);

		// A null value means the property was cleared.
		const TCHAR* StoredValue = Value.IsEmpty() ? nullptr : Session.StoreString(Value);
		Provider.AppendObjectProperty(WorldId, Context.EventTime.AsSeconds(Cycle), ObjectId, Session.StoreString(Key), StoredValue);
		break;
	}
	}

	// Extend the session's known duration to cover this event's time, so tracked-object data stays within the
	// scrubbable range even when ObjectTracking is captured as the only channel (nothing else advances the
	// session clock). All timestamped events carry a non-zero Cycle; ObjectDescription (no Cycle) is skipped.
	// We are already inside the FAnalysisSessionEditScope opened at the top of OnEvent.
	const uint64 DurationCycle = EventData.GetValue<uint64>("Cycle", 0);
	if (DurationCycle != 0)
	{
		Session.UpdateDurationSeconds(Context.EventTime.AsSeconds(DurationCycle));
	}

	return true;
}
