// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetricsTraceAnalysis.h"

#include "Containers/UnrealString.h"
#include "HAL/LowLevelMemTracker.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "Common/Utils.h"
#include "Model/MetricsProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace TraceServices
{

FMetricsAnalyzer::FMetricsAnalyzer(IAnalysisSession& InSession, FMetricsProvider& InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
}

void FMetricsAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	auto& Builder = Context.InterfaceBuilder;

#define ROUTE_EVENT(Event) Builder.RouteEvent(RouteId_##Event, "Metrics", #Event)
	ROUTE_EVENT(BeginCollection);
	ROUTE_EVENT(EndCollection);
	ROUTE_EVENT(Metric);
	ROUTE_EVENT(MetricText);
#undef ROUTE_EVENT
}

void FMetricsAnalyzer::OnAnalysisEnd()
{
	// A collection the trace cut short is missing values, with no sign of which.
	FProviderEditScopeLock _(Provider);
	const int32 NumDiscarded = Provider.DiscardIncompleteCollections();
	if (NumDiscarded > 0)
	{
		UE_LOGF(LogTraceServices, Warning, "[Metrics] Analysis ended with %d collection(s) missing their BeginCollection or EndCollection; discarding them.", NumDiscarded);
	}
}

/** No default case, so that adding a unit to EMetricUnit without mapping it here is a compiler warning. */
static EMetricUnit ReadMetricUnit(const UE::Trace::IAnalyzer::FEventData& EventData)
{
	const EMetricUnit Unit = EMetricUnit(EventData.GetValue<uint8>("Unit"));
	switch (Unit)
	{
	case EMetricUnit::Count:
	case EMetricUnit::Bytes:
	case EMetricUnit::Enum:
		return Unit;
	case EMetricUnit::Text:
		ensureMsgf(false, TEXT("[Metrics] Encountered metric event with Text unit, this should not happen."));
		break;
	}
	// Units added by a newer runtime are shown as plain numbers.
	return EMetricUnit::Count;
}

bool FMetricsAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FMetricsAnalyzer"));

	const auto& EventData = Context.EventData;

	switch (RouteId)
	{

	case RouteId_BeginCollection:
	{
		const uint32 CollectionId = EventData.GetValue<uint32>("Id");
		const double Time = Context.EventTime.AsSeconds(EventData.GetValue<uint64>("Cycle"));

		const TCHAR* PersistentReason = TEXT("");
		FStringView Reason;
		if (EventData.GetString("Reason", Reason) && !Reason.IsEmpty())
		{
			PersistentReason = Session.StoreString(Reason);
		}

		FProviderEditScopeLock _(Provider);
		Provider.BeginCollection(CollectionId, PersistentReason, Time);
		break;
	}

	case RouteId_EndCollection:
	{
		const uint32 CollectionId = EventData.GetValue<uint32>("Id");
		const double Time = Context.EventTime.AsSeconds(EventData.GetValue<uint64>("Cycle"));

		FProviderEditScopeLock _(Provider);
		Provider.EndCollection(CollectionId, Time);
		break;
	}

	case RouteId_Metric:
	case RouteId_MetricText:
	{
		const uint32 CollectionId = EventData.GetValue<uint32>("CollectionId");
		FAnsiStringView Name;
		if (!EventData.GetString("Name", Name) || Name.IsEmpty())
		{
			break;
		}

		FMetricValue Metric;
		if (RouteId == RouteId_Metric)
		{
			Metric.Value = EventData.GetValue<int64>("Value");
			Metric.Unit = ReadMetricUnit(EventData);
		}
		else
		{
			FStringView TextValue;
			if (!EventData.GetString("Value", TextValue) || TextValue.IsEmpty())
			{
				break;
			}
			Metric.TextValue = Session.StoreString(TextValue);
			Metric.Unit = EMetricUnit::Text;
		}

		Metric.Name = Session.StoreString(FString(Name));

		if (CollectionId == 0)
		{
			if (++NumWarnings < MaxWarningMessages)
			{
				UE_LOGF(LogTraceServices, Warning, "[Metrics] Ignoring metric %ls without a collection id.", Metric.Name);
			}
			break;
		}

		FProviderEditScopeLock _(Provider);
		Provider.SetMetric(CollectionId, Metric);
		break;
	}

	} // switch (RouteId)

	return true;
}

} // namespace TraceServices
