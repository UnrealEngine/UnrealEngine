// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Hash/Fnv.h"
#include "IObjectTrackingProvider.h"
#include "Insights/ViewModels/TooltipDrawState.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SObjectTrackingFilterPanel.h"

#define LOCTEXT_NAMESPACE "ObjectTrackingSpatialPlotViewExtender"

static FLinearColor HashStringToColor(const TCHAR* InString)
{
	// Deterministic color per label so a given category/event keeps the same color across traces.
	const uint32 Hash = UE::HashStringFNV1a32(FStringView(InString));

	// Vary all 3 of HSV to increase the color space, but stay in vivid and bright colors
	const uint8 Hue = static_cast<uint8>((Hash >> 24) & 0xFF); // [0, 255]
	const uint8 Saturation = static_cast<uint8>(192 + ((Hash >> 16) & 0x3F)); // [192, 255]
	const uint8 Value = static_cast<uint8>(192 + ((Hash >> 8) & 0x3F)); // [192, 255]

	return FLinearColor::MakeFromHSV8(Hue, Saturation, Value);
}

static FLinearColor GetCategoryColor(const TCHAR* InCategory)
{
	return HashStringToColor(InCategory);
}

static FLinearColor GetEventColor(const TCHAR* InEventName)
{
	return HashStringToColor(InEventName);
}

void FObjectTrackingSpatialPlotViewExtender::OnBeginSession(const TraceServices::IAnalysisSession& InAnalysisSession)
{
	AnalysisSession = &InAnalysisSession;
	ObjectTrackingProvider = ReadObjectTrackingProvider(InAnalysisSession);

	CachedCurrentTraceTime = 0.0;
	FilterChangeSerial = 0;
	bShowTrails = false;
	TrailLengthSeconds = 10.0f;
	CategoryVisibility.Empty();
	EventTypeVisibility.Empty();
}

void FObjectTrackingSpatialPlotViewExtender::OnEndSession()
{
	AnalysisSession = nullptr;
	ObjectTrackingProvider = nullptr;
	CachedCurrentTraceTime = 0.0;
	FilterChangeSerial = 0;
	CategoryVisibility.Empty();
	EventTypeVisibility.Empty();
}

FName FObjectTrackingSpatialPlotViewExtender::GetLayerName() const
{
	return FName("ObjectTracking");
}

FText FObjectTrackingSpatialPlotViewExtender::GetLayerDisplayName() const
{
	return LOCTEXT("ObjectTrackingLayerDisplayName", "Tracked Objects");
}

void FObjectTrackingSpatialPlotViewExtender::EnumerateMarkers(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotMarker&)> InCallback)
{
	if (!ObjectTrackingProvider || !AnalysisSession)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

	const double CurrentTime = CachedCurrentTraceTime;

	// Use a simple counter for Marker.Id for now, it's only used for hover detection.
	// Could be upgrade to a hash if we need to resolve markers back to their source object/event.
	uint64 NextMarkerId = 0;

	// Draw markers from every world active at the current time.
	// Future improvement: add option to filter server and client worlds in networked captures (PIE)
	ObjectTrackingProvider->EnumerateWorldsAtTime(CurrentTime, [this, CurrentTime, &InCallback, &NextMarkerId](const FObjectTrackingWorldInfo& World)
	{
		const uint64 WorldId = World.WorldId;

		// Object position dots (filtered by category).
		ObjectTrackingProvider->EnumerateObjectsAtTime(WorldId, CurrentTime, [this, WorldId, CurrentTime, &InCallback, &NextMarkerId](const FTrackedObjectInfo& Info)
		{
			if (!IsCategoryVisibleByName(Info.Category))
			{
				return;
			}

			const TOptional<FVector> Location = ObjectTrackingProvider->GetObjectLocationAtTime(WorldId, Info.Id, CurrentTime);
			if (!Location.IsSet())
			{
				// Present at this time but no position sample yet.
				return;
			}

			UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
			Marker.Id = ++NextMarkerId;
			// Pack everything the tooltip/clipboard needs into Label (the host never renders marker labels).
			Marker.Label = FText::Format(LOCTEXT("ObjectMarkerFmt", "{1}: {0}"), FText::FromString(Info.Name), FText::FromString(Info.Category));
			Marker.Color = GetCategoryColor(Info.Category);
			Marker.Position = FVector2D(Location->X, Location->Y);

			InCallback(Marker);
		});

		// Event markers for events near the current time. EventLingerSeconds makes events display for a duration after they happen so they are easier to see
		const double EventStartTime = CurrentTime - static_cast<double>(EventLingerSeconds);
		ObjectTrackingProvider->EnumerateEventsInRange(WorldId, EventStartTime, CurrentTime, [this, &InCallback, &NextMarkerId](const FTrackedObjectEvent& Event)
		{
			if (!IsEventTypeVisibleByName(Event.Name))
			{
				return;
			}

			const FString EventName(Event.Name);

			UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
			Marker.Id = ++NextMarkerId;
			// "Event: <name>" so the tooltip/clipboard reads clearly as an event rather than an object.
			Marker.Label = FText::Format(LOCTEXT("EventMarkerFmt", "Event: {0}"), FText::FromString(EventName));
			Marker.Color = GetEventColor(Event.Name);
			Marker.Position = FVector2D(Event.Location.X, Event.Location.Y);

			InCallback(Marker);
		});
	});
}

void FObjectTrackingSpatialPlotViewExtender::EnumeratePolylines(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotPolyline&)> InCallback)
{
	if (!bShowTrails || !ObjectTrackingProvider || !AnalysisSession)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

	const double CurrentTime = CachedCurrentTraceTime;
	const double TrailStartTime = CurrentTime - static_cast<double>(TrailLengthSeconds);

	// Trails for objects in every world active
	ObjectTrackingProvider->EnumerateWorldsAtTime(CurrentTime, [this, CurrentTime, TrailStartTime, &InCallback](const FObjectTrackingWorldInfo& World)
	{
		const uint64 WorldId = World.WorldId;

		ObjectTrackingProvider->EnumerateObjectsAtTime(WorldId, CurrentTime, [this, WorldId, CurrentTime, TrailStartTime, &InCallback](const FTrackedObjectInfo& Info)
		{
			if (!IsCategoryVisibleByName(Info.Category))
			{
				return;
			}

			UE::Insights::SpatialProfiler::FSpatialPlotPolyline Polyline;
			Polyline.Id = Info.Id;
			Polyline.Color = GetCategoryColor(Info.Category).CopyWithNewOpacity(0.6f);
			Polyline.Thickness = 2.0f;

			ObjectTrackingProvider->EnumerateObjectUpdates(WorldId, Info.Id, TrailStartTime, CurrentTime, [&Polyline](const FTrackedObjectUpdate& Update)
			{
				Polyline.Points.Add(FVector2D(Update.Location.X, Update.Location.Y));
			});

			if (Polyline.Points.Num() >= 2)
			{
				InCallback(Polyline);
			}
		});
	});
}

TOptional<UE::Insights::SpatialProfiler::FSpatialPlotLegend> FObjectTrackingSpatialPlotViewExtender::GetLegend() const
{
	if (!ObjectTrackingProvider || !AnalysisSession)
	{
		return {};
	}

	UE::Insights::SpatialProfiler::FSpatialPlotLegend Legend;
	Legend.Title = LOCTEXT("LegendTitle", "Tracked Objects");
	Legend.Type = UE::Insights::SpatialProfiler::ESpatialPlotLegendType::Discrete;

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

	// First count tracked objects per category to show counts in the legend
	const double CurrentTime = CachedCurrentTraceTime;
	TMap<FString, int32> CountByCategory;
	ObjectTrackingProvider->EnumerateWorldsAtTime(CurrentTime, [this, CurrentTime, &CountByCategory](const FObjectTrackingWorldInfo& World)
	{
		ObjectTrackingProvider->EnumerateObjectsAtTime(World.WorldId, CurrentTime, [&CountByCategory](const FTrackedObjectInfo& Info)
		{
			CountByCategory.FindOrAdd(FString(Info.Category))++;
		});
	});

	ObjectTrackingProvider->EnumerateCategories([&Legend, &CountByCategory](const TCHAR* Category)
	{
		UE::Insights::SpatialProfiler::FSpatialPlotLegendEntry Entry;
		Entry.Color = GetCategoryColor(Category);
		Entry.Label = FText::Format(LOCTEXT("LegendCategoryFmt", "{0} ({1})"),
			FText::FromString(FString(Category)),
			FText::AsNumber(CountByCategory.FindRef(FString(Category))));
		Legend.Entries.Add(MoveTemp(Entry));
	});

	ObjectTrackingProvider->EnumerateEventTypes([&Legend](const TCHAR* EventType)
	{
		UE::Insights::SpatialProfiler::FSpatialPlotLegendEntry Entry;
		Entry.Color = GetEventColor(EventType);
		Entry.Label = FText::Format(LOCTEXT("LegendEventFmt", "Event: {0}"), FText::FromString(EventType));
		Legend.Entries.Add(MoveTemp(Entry));
	});

	if (Legend.Entries.IsEmpty())
	{
		return {};
	}

	return Legend;
}

bool FObjectTrackingSpatialPlotViewExtender::AppendTooltip(FTooltipDrawState& InOutTooltip, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const
{
	// Everything the tooltip shows is packed into the marker at creation time (Label + Position), so this needs no
	// session access and no id resolution. That also removes the cross-world / duplicate-event id ambiguity that
	// resolving Marker.Id back to a tracked object suffered from.
	bool bAddedContent = false;

	for (const UE::Insights::SpatialProfiler::FSpatialPlotMarker& Marker : InHitTestResult.Markers)
	{
		InOutTooltip.AddTitle(Marker.Label.ToString());
		InOutTooltip.AddNameValueTextLine(LOCTEXT("TooltipPosition", "Position").ToString(), Marker.Position.ToString());
		bAddedContent = true;
	}

	return bAddedContent;
}

bool FObjectTrackingSpatialPlotViewExtender::ExtendContextMenu(FMenuBuilder& InOutMenuBuilder, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const
{
	// Read straight from the hit-tested markers (Label), with no session access or id resolution. Every marker gets
	// a copy entry; its label already carries the full description.
	bool bAddedContent = false;

	for (const UE::Insights::SpatialProfiler::FSpatialPlotMarker& Marker : InHitTestResult.Markers)
	{
		InOutMenuBuilder.BeginSection(NAME_None, Marker.Label);
		InOutMenuBuilder.AddMenuEntry(
			LOCTEXT("CopyMarkerLabel", "Copy Description To Clipboard"),
			LOCTEXT("CopyMarkerLabelTooltip", "Copy this marker's description into the clipboard"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([ClipboardText = Marker.Label.ToString()]() { FPlatformApplicationMisc::ClipboardCopy(*ClipboardText); })),
			NAME_None,
			EUserInterfaceActionType::Button
		);
		InOutMenuBuilder.EndSection();
		bAddedContent = true;
	}

	return bAddedContent;
}

void FObjectTrackingSpatialPlotViewExtender::Tick(const UE::Insights::SpatialProfiler::FSpatialPlotViewExtenderTickParams& InTickParams)
{
	// The draw state is rebuilt whenever the trace time changes (see SSpatialPlotView::CacheExtenderDrawStates),
	// so simply tracking the current time here is enough for the marker/polyline queries to follow the cursor.
	CachedCurrentTraceTime = InTickParams.CurrentTraceTime;
}

uint32 FObjectTrackingSpatialPlotViewExtender::GetChangeSerial() const
{
	uint32 ChangeSerial = FilterChangeSerial;
	if (ObjectTrackingProvider && AnalysisSession)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		ChangeSerial += ObjectTrackingProvider->GetChangeSerial();
	}
	return ChangeSerial;
}

bool FObjectTrackingSpatialPlotViewExtender::HasDataForSession(const TraceServices::IAnalysisSession& InAnalysisSession) const
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(InAnalysisSession);
	if (const IObjectTrackingProvider* Provider = InAnalysisSession.ReadProvider<IObjectTrackingProvider>(GetObjectTrackingProviderName()))
	{
		return Provider->GetWorldCount() > 0;
	}
	return false;
}

bool FObjectTrackingSpatialPlotViewExtender::HasControlPanel() const
{
	return true;
}

TSharedPtr<SWidget> FObjectTrackingSpatialPlotViewExtender::CreateControlPanel()
{
	return SNew(SObjectTrackingFilterPanel)
		.Extender(this);
}

void FObjectTrackingSpatialPlotViewExtender::SetShowTrails(bool bInShowTrails)
{
	bShowTrails = bInShowTrails;
	FilterChangeSerial++;
}

void FObjectTrackingSpatialPlotViewExtender::SetTrailLengthSeconds(float InSeconds)
{
	TrailLengthSeconds = FMath::Max(0.0f, InSeconds);
	FilterChangeSerial++;
}

uint32 FObjectTrackingSpatialPlotViewExtender::GetFilterSetSerial() const
{
	if (ObjectTrackingProvider && AnalysisSession)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		return ObjectTrackingProvider->GetFilterSetSerial();
	}
	return 0;
}

void FObjectTrackingSpatialPlotViewExtender::EnumerateCategories(TFunctionRef<void(const FString&)> InCallback) const
{
	if (ObjectTrackingProvider && AnalysisSession)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		ObjectTrackingProvider->EnumerateCategories([&InCallback](const TCHAR* Category)
		{
			InCallback(FString(Category));
		});
	}
}

bool FObjectTrackingSpatialPlotViewExtender::IsCategoryVisible(const FString& InCategory) const
{
	const bool* Override = CategoryVisibility.Find(InCategory);
	return Override ? *Override : true;
}

void FObjectTrackingSpatialPlotViewExtender::SetCategoryVisible(const FString& InCategory, bool bInVisible)
{
	CategoryVisibility.Add(InCategory, bInVisible);
	FilterChangeSerial++;
}

void FObjectTrackingSpatialPlotViewExtender::EnumerateEventTypes(TFunctionRef<void(const FString&)> InCallback) const
{
	if (ObjectTrackingProvider && AnalysisSession)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		ObjectTrackingProvider->EnumerateEventTypes([&InCallback](const TCHAR* EventType)
		{
			InCallback(FString(EventType));
		});
	}
}

bool FObjectTrackingSpatialPlotViewExtender::IsEventTypeVisible(const FString& InEventType) const
{
	const bool* Override = EventTypeVisibility.Find(InEventType);
	return Override ? *Override : true;
}

void FObjectTrackingSpatialPlotViewExtender::SetEventTypeVisible(const FString& InEventType, bool bInVisible)
{
	EventTypeVisibility.Add(InEventType, bInVisible);
	FilterChangeSerial++;
}

bool FObjectTrackingSpatialPlotViewExtender::IsCategoryVisibleByName(const TCHAR* InCategory) const
{
	// Query the map by hash to avoid allocating an FString
	const bool* Override = CategoryVisibility.FindByHash(GetTypeHash(FStringView(InCategory)), InCategory);
	return Override ? *Override : true;
}

bool FObjectTrackingSpatialPlotViewExtender::IsEventTypeVisibleByName(const TCHAR* InEventType) const
{
	// Query the map by hash to avoid allocating an FString
	const bool* Override = EventTypeVisibility.FindByHash(GetTypeHash(FStringView(InEventType)), InEventType);
	return Override ? *Override : true;
}

#undef LOCTEXT_NAMESPACE
