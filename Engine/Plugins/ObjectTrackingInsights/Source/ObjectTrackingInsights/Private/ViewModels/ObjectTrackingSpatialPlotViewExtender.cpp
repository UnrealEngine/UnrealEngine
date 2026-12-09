// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"

#include "Algo/AnyOf.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Hash/Fnv.h"
#include "IObjectTrackingProvider.h"
#include "InsightsCore/Timing/ViewModels/TooltipDrawState.h"
#include "Spatial/PointHashGrid3.h"
#include "UObject/Class.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SObjectTrackingFilterPanel.h"

#define LOCTEXT_NAMESPACE "ObjectTrackingSpatialPlotViewExtender"

namespace UE::ObjectTrackingInsights::Private
{
	// Cell size of the reference-location hash grid (50m). Queries iterate the cells overlapping their search radius.
	constexpr double RefLocationGridCellSize = 5000.0;

	// Reference categories with more locations than this get a hash grid; smaller ones are scanned directly.
	constexpr int32 RefLocationGridMinLocations = 10;
}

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

// Appends the outline points of InShape centered on InCenter. InSize is the square side length or the circle radius.
static void BuildMarkerShapePoints(EObjectTrackingMarkerShape InShape, const FVector2D& InCenter, float InSize, TArray<FVector2D>& OutPoints)
{
	switch (InShape)
	{
	case EObjectTrackingMarkerShape::Square:
	{
		const double Half = InSize * 0.5;
		OutPoints.Add(InCenter + FVector2D(-Half, -Half));
		OutPoints.Add(InCenter + FVector2D( Half, -Half));
		OutPoints.Add(InCenter + FVector2D( Half,  Half));
		OutPoints.Add(InCenter + FVector2D(-Half,  Half));
		OutPoints.Add(InCenter + FVector2D(-Half, -Half)); // close the loop
		break;
	}
	case EObjectTrackingMarkerShape::Circle:
	{
		const double Radius = InSize;
		constexpr int32 NumSegments = 32;
		OutPoints.Reserve(NumSegments + 1);
		for (int32 SegmentIndex = 0; SegmentIndex <= NumSegments; ++SegmentIndex)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * (static_cast<double>(SegmentIndex) / static_cast<double>(NumSegments));
			OutPoints.Add(InCenter + FVector2D(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius));
		}
		break;
	}
	case EObjectTrackingMarkerShape::None:
	default:
		break;
	}
}

const FObjectTrackingCategoryRenderSettings* FObjectTrackingSpatialPlotViewExtender::FindCategoryRenderSettings(const TCHAR* InCategory) const
{
	return CategoryRenderSettings.FindByHash(GetTypeHash(FStringView(InCategory)), InCategory);
}

FLinearColor FObjectTrackingSpatialPlotViewExtender::ResolveObjectColor(uint64 InWorldId, double InCurrentTime, uint64 InObjectId,
	const TCHAR* InCategory, const FVector& InLocation, FRefLocationsCache& RefLocationsCache) const
{
	const FObjectTrackingCategoryRenderSettings* Settings = FindCategoryRenderSettings(InCategory);

	if (!Settings || Settings->ColorMode == EObjectTrackingCategoryColorMode::Auto)
	{
		return GetCategoryColor(InCategory);
	}

	if (Settings->ColorMode == EObjectTrackingCategoryColorMode::Manual)
	{
		return Settings->ManualColor;
	}

	// DistanceFromCategory: color by distance to the nearest object of the reference category.
	const FString& RefCategory = Settings->DistanceReferenceCategory;

	const float DistanceMax = Settings->DistanceMax;

	if (RefCategory.IsEmpty() || !ObjectTrackingProvider || DistanceMax <= 0.0f)
	{
		return Settings->ColorFar;
	}

	// Populate the reference-category location list on first use (session read scope is already held by the caller).
	FRefCategoryLocations* RefLocations = RefLocationsCache.Find(RefCategory);
	if (!RefLocations)
	{
		RefLocations = &RefLocationsCache.Add(RefCategory);
		ObjectTrackingProvider->EnumerateObjectsAtTime(InWorldId, InCurrentTime,
			[this, InWorldId, InCurrentTime, &RefCategory, RefLocations](const FTrackedObjectInfo& RefInfo)
		{
			if (RefCategory.Equals(RefInfo.Category))
			{
				const TOptional<FVector> RefLoc = ObjectTrackingProvider->GetObjectLocationAtTime(InWorldId, RefInfo.Id, InCurrentTime);
				if (RefLoc.IsSet())
				{
					RefLocations->Locations.Add({ RefInfo.Id, RefLoc.GetValue() });
				}
			}
		});

		if (RefLocations->Locations.Num() > UE::ObjectTrackingInsights::Private::RefLocationGridMinLocations)
		{
			RefLocations->Grid = MakeUnique<FRefLocationGrid>(UE::ObjectTrackingInsights::Private::RefLocationGridCellSize, INDEX_NONE);
			RefLocations->Grid->Reserve(RefLocations->Locations.Num());
			for (int32 Index = 0; Index < RefLocations->Locations.Num(); ++Index)
			{
				RefLocations->Grid->InsertPointUnsafe(Index, RefLocations->Locations[Index].Location);
			}
		}
	}

	if (RefLocations->Locations.IsEmpty())
	{
		return Settings->ColorFar;
	}

	// Nearest search within DistanceMax. The object itself is skipped so a category can reference itself (distance to
	// its nearest sibling).
	const TArray<FRefObjectLocation>& Locations = RefLocations->Locations;
	int32 NearestIndex = INDEX_NONE;
	double NearestDistSq = 0.0;
	if (RefLocations->Grid)
	{
		const TPair<int32, double> Nearest = RefLocations->Grid->FindNearestInRadius(InLocation, DistanceMax,
			[&Locations, &InLocation](const int32& Index) { return FVector::DistSquared(InLocation, Locations[Index].Location); },
			[&Locations, InObjectId](const int32& Index) { return Locations[Index].ObjectId == InObjectId; });
		NearestIndex = Nearest.Key;
		NearestDistSq = Nearest.Value;
	}
	else
	{
		// Too few locations to be worth a grid: scan them directly.
		NearestDistSq = FMath::Square(static_cast<double>(DistanceMax));
		for (int32 Index = 0; Index < Locations.Num(); ++Index)
		{
			if (Locations[Index].ObjectId != InObjectId)
			{
				const double DistSq = FVector::DistSquared(InLocation, Locations[Index].Location);
				if (DistSq <= NearestDistSq)
				{
					NearestIndex = Index;
					NearestDistSq = DistSq;
				}
			}
		}
	}

	if (NearestIndex == INDEX_NONE)
	{
		// No reference object other than this one within range.
		return Settings->ColorFar;
	}

	const double NearestDist = FMath::Sqrt(NearestDistSq);
	const float DistanceMin = FMath::Min(Settings->DistanceMin, DistanceMax);
	const float Range = DistanceMax - DistanceMin;
	// Min == Max degenerates to a hard step at DistanceMax.
	const float Alpha = Range > 0.0f
		? FMath::Clamp((static_cast<float>(NearestDist) - DistanceMin) / Range, 0.0f, 1.0f)
		: (NearestDist < DistanceMax ? 0.0f : 1.0f);
	return FMath::Lerp(Settings->ColorNear, Settings->ColorFar, Alpha);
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
	HiddenPropertyValues.Empty();
	MarkerSources.Empty();
	CurrentPropertyCounts.Empty();
	++SessionSerial;

	// Per-category render customization is persisted for the local user; load it once and keep it across sessions.
	if (!bRenderSettingsLoaded)
	{
		UE::ObjectTrackingInsights::RenderSettings::Load(CategoryRenderSettings);
		bRenderSettingsLoaded = true;
	}
}

void FObjectTrackingSpatialPlotViewExtender::OnEndSession()
{
	// Safety net for any in-memory edit whose commit never came through.
	SaveCategoryRenderSettings();

	AnalysisSession = nullptr;
	ObjectTrackingProvider = nullptr;
	CachedCurrentTraceTime = 0.0;
	FilterChangeSerial = 0;
	CategoryVisibility.Empty();
	EventTypeVisibility.Empty();
	HiddenPropertyValues.Empty();
	MarkerSources.Empty();
	CurrentPropertyCounts.Empty();
	++SessionSerial;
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
	// Reset keeps the allocation, so rebuilding while scrubbing doesn't reallocate.
	MarkerSources.Reset();
	CurrentPropertyCounts.Reset();

	if (!ObjectTrackingProvider || !AnalysisSession)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

	const double CurrentTime = CachedCurrentTraceTime;
	MarkerSourcesTime = CurrentTime;

	// Marker.Id is the marker's index in MarkerSources + 1. It's used for hover detection and to find the marker's object.

	// Draw markers from every world active at the current time.
	// Future improvement: add option to filter server and client worlds in networked captures (PIE)
	ObjectTrackingProvider->EnumerateWorldsAtTime(CurrentTime, [this, CurrentTime, &InCallback](const FObjectTrackingWorldInfo& World)
	{
		const uint64 WorldId = World.WorldId;

		// Scratch cache of reference-category locations, shared across this world's objects (see ResolveObjectColor).
		FRefLocationsCache RefLocationsCache;

		// Object position dots (filtered by category).
		ObjectTrackingProvider->EnumerateObjectsAtTime(WorldId, CurrentTime, [this, WorldId, CurrentTime, &InCallback, &RefLocationsCache](const FTrackedObjectInfo& Info)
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

			// One pass counts the properties and applies their filters. Counted regardless, so a hidden value still reports how many
			// objects it hides.
			bool bHidden = false;
			ObjectTrackingProvider->EnumerateObjectPropertiesAtTime(WorldId, Info.Id, CurrentTime,
				[this, &bHidden](const FTrackedObjectProperty& Property)
			{
				FCurrentPropertyKeyCounts& KeyCounts = CurrentPropertyCounts.FindOrAdd(Property.Key);
				++KeyCounts.ObjectCount;
				++KeyCounts.ValueObjectCounts.FindOrAdd(Property.Value);
				bHidden |= IsPropertyHidden(Property);
			});

			if (bHidden)
			{
				return;
			}

			MarkerSources.Add(FMarkerSource{ WorldId, Info.Id });

			UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
			Marker.Id = MarkerSources.Num();
			// Pack the description into Label (the host never renders marker labels). Properties are looked up on hover.
			Marker.Label = FText::Format(LOCTEXT("ObjectMarkerFmt", "{1}: {0}"), FText::FromString(Info.Name), FText::FromString(Info.Category));
			Marker.Color = ResolveObjectColor(WorldId, CurrentTime, Info.Id, Info.Category, Location.GetValue(), RefLocationsCache);
			Marker.Position = FVector2D(Location->X, Location->Y);

			InCallback(Marker);
		});

		// Event markers for events near the current time. EventLingerSeconds makes events display for a duration after they happen so they are easier to see
		const double EventStartTime = CurrentTime - static_cast<double>(EventLingerSeconds);
		ObjectTrackingProvider->EnumerateEventsInRange(WorldId, EventStartTime, CurrentTime, [this, WorldId, &InCallback](const FTrackedObjectEvent& Event)
		{
			if (!IsEventTypeVisibleByName(Event.Name))
			{
				return;
			}

			const FString EventName(Event.Name);

			MarkerSources.Add(FMarkerSource{ WorldId, 0 });

			UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
			Marker.Id = MarkerSources.Num();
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
	if (!ObjectTrackingProvider || !AnalysisSession)
	{
		return;
	}

	const bool bHasAnyMarkerWithShape = Algo::AnyOf(CategoryRenderSettings, [](const TPair<FString, FObjectTrackingCategoryRenderSettings>& Pair)
	{
		return Pair.Value.MarkerShape != EObjectTrackingMarkerShape::None && Pair.Value.ShapeSize > 0.0f;
	});

	if (!bShowTrails && !bHasAnyMarkerWithShape)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

	const double CurrentTime = CachedCurrentTraceTime;
	const double TrailStartTime = CurrentTime - static_cast<double>(TrailLengthSeconds);

	// Trails and shapes for objects in every world active
	ObjectTrackingProvider->EnumerateWorldsAtTime(CurrentTime, [this, CurrentTime, TrailStartTime, &InCallback](const FObjectTrackingWorldInfo& World)
	{
		const uint64 WorldId = World.WorldId;

		// Scratch cache of reference-category locations, shared across this world's objects (see ResolveObjectColor).
		FRefLocationsCache RefLocationsCache;

		ObjectTrackingProvider->EnumerateObjectsAtTime(WorldId, CurrentTime, [this, WorldId, CurrentTime, TrailStartTime, &InCallback, &RefLocationsCache](const FTrackedObjectInfo& Info)
		{
			if (!IsObjectVisible(WorldId, Info.Id, Info.Category, CurrentTime))
			{
				return;
			}

			const FObjectTrackingCategoryRenderSettings* Settings = FindCategoryRenderSettings(Info.Category);
			const bool bHasShape = Settings && Settings->MarkerShape != EObjectTrackingMarkerShape::None && Settings->ShapeSize > 0.0f;
			if (!bHasShape && !bShowTrails)
			{
				return;
			}

			// Color trails/shapes by the object's current-time color, matching its dot.
			const TOptional<FVector> CurrentLocation = ObjectTrackingProvider->GetObjectLocationAtTime(WorldId, Info.Id, CurrentTime);
			const FLinearColor ObjectColor = CurrentLocation.IsSet()
				? ResolveObjectColor(WorldId, CurrentTime, Info.Id, Info.Category, CurrentLocation.GetValue(), RefLocationsCache)
				: GetCategoryColor(Info.Category);

			// Marker shape outline, centered on the object, drawn in world units (independent of trails).
			if (bHasShape && CurrentLocation.IsSet())
			{
				UE::Insights::SpatialProfiler::FSpatialPlotPolyline Shape;
				Shape.Id = Info.Id;
				Shape.Color = ObjectColor.CopyWithNewOpacity(0.8f);
				Shape.Thickness = 1.5f;
				BuildMarkerShapePoints(Settings->MarkerShape, FVector2D(CurrentLocation->X, CurrentLocation->Y), Settings->ShapeSize, Shape.Points);

				if (Shape.Points.Num() >= 2)
				{
					InCallback(Shape);
				}
			}

			// Movement trail.
			if (bShowTrails)
			{
				UE::Insights::SpatialProfiler::FSpatialPlotPolyline Polyline;
				Polyline.Id = Info.Id;
				Polyline.Color = ObjectColor.CopyWithNewOpacity(0.6f);
				Polyline.Thickness = 2.0f;

				ObjectTrackingProvider->EnumerateObjectUpdates(WorldId, Info.Id, TrailStartTime, CurrentTime, [&Polyline](const FTrackedObjectUpdate& Update)
				{
					Polyline.Points.Add(FVector2D(Update.Location.X, Update.Location.Y));
				});

				if (Polyline.Points.Num() >= 2)
				{
					InCallback(Polyline);
				}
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

	// Count objects per category to show counts in the legend.
	const double CurrentTime = CachedCurrentTraceTime;
	TMap<FStringView, int32> CountByCategory;
	ObjectTrackingProvider->EnumerateWorldsAtTime(CurrentTime, [this, CurrentTime, &CountByCategory](const FObjectTrackingWorldInfo& World)
	{
		ObjectTrackingProvider->EnumerateObjectsAtTime(World.WorldId, CurrentTime, [&CountByCategory](const FTrackedObjectInfo& Info)
		{
			CountByCategory.FindOrAdd(Info.Category)++;
		});
	});

	ObjectTrackingProvider->EnumerateCategories([this, &Legend, &CountByCategory](const TCHAR* Category)
	{
		const FText CategoryLabel = FText::Format(LOCTEXT("LegendCategoryFmt", "{0} ({1})"),
			FText::FromString(Category),
			FText::AsNumber(CountByCategory.FindRef(Category)));

		const FObjectTrackingCategoryRenderSettings* Settings = FindCategoryRenderSettings(Category);
		const EObjectTrackingCategoryColorMode ColorMode = Settings ? Settings->ColorMode : EObjectTrackingCategoryColorMode::Auto;

		UE::Insights::SpatialProfiler::FSpatialPlotLegendEntry Entry;
		Entry.Label = CategoryLabel;

		switch (ColorMode)
		{
		case EObjectTrackingCategoryColorMode::Manual:
			Entry.Color = Settings->ManualColor;
			break;
		case EObjectTrackingCategoryColorMode::DistanceFromCategory:
		{
			// Single entry whose swatch is a near->far gradient. Keep the count in parentheses (like other entries),
			// and the distance reference in brackets.
			const FText ReferenceText = Settings->DistanceReferenceCategory.IsEmpty()
				? LOCTEXT("LegendCategoryDistNone", "(none)")
				: FText::FromString(Settings->DistanceReferenceCategory);

			Entry.Color = Settings->ColorNear;
			Entry.GradientEndColor = Settings->ColorFar;
			Entry.Label = FText::Format(LOCTEXT("LegendCategoryDistFmt", "{0} [dist to {1}]"), CategoryLabel, ReferenceText);
			break;
		}
		case EObjectTrackingCategoryColorMode::Auto:
		default:
			Entry.Color = GetCategoryColor(Category);
			break;
		}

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
	// The description is packed into the marker at creation time (Label + Position). Properties are resolved through
	// MarkerSources, filled by the same enumeration as the hit-tested markers, which avoids the cross-world /
	// duplicate-event id ambiguity of resolving Marker.Id back to a tracked object.
	bool bAddedContent = false;

	for (const UE::Insights::SpatialProfiler::FSpatialPlotMarker& Marker : InHitTestResult.Markers)
	{
		InOutTooltip.AddTitle(Marker.Label.ToString());
		InOutTooltip.AddNameValueTextLine(LOCTEXT("TooltipPosition", "Position").ToString(), Marker.Position.ToString());
		EnumerateMarkerProperties(Marker.Id, [&InOutTooltip](const FTrackedObjectProperty& Property)
		{
			InOutTooltip.AddNameValueTextLine(Property.Key, Property.Value);
		});
		bAddedContent = true;
	}

	return bAddedContent;
}

bool FObjectTrackingSpatialPlotViewExtender::ExtendContextMenu(FMenuBuilder& InOutMenuBuilder, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const
{
	// Every marker gets a copy entry: its label, plus the object's properties resolved through MarkerSources like the tooltip.
	bool bAddedContent = false;

	for (const UE::Insights::SpatialProfiler::FSpatialPlotMarker& Marker : InHitTestResult.Markers)
	{
		FString ClipboardText = Marker.Label.ToString();
		EnumerateMarkerProperties(Marker.Id, [&ClipboardText](const FTrackedObjectProperty& Property)
		{
			ClipboardText.Appendf(TEXT("\n%s: %s"), Property.Key, Property.Value);
		});

		InOutMenuBuilder.BeginSection(NAME_None, Marker.Label);
		InOutMenuBuilder.AddMenuEntry(
			LOCTEXT("CopyMarkerLabel", "Copy Description To Clipboard"),
			LOCTEXT("CopyMarkerLabelTooltip", "Copy this marker's description into the clipboard"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([ClipboardText = MoveTemp(ClipboardText)]() { FPlatformApplicationMisc::ClipboardCopy(*ClipboardText); })),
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

const FObjectTrackingCategoryRenderSettings& FObjectTrackingSpatialPlotViewExtender::GetCategoryRenderSettings(const FString& InCategory) const
{
	if (const FObjectTrackingCategoryRenderSettings* Settings = CategoryRenderSettings.Find(InCategory))
	{
		return *Settings;
	}
	static const FObjectTrackingCategoryRenderSettings DefaultSettings;
	return DefaultSettings;
}

void FObjectTrackingSpatialPlotViewExtender::SetCategoryRenderSettings(const FString& InCategory, const FObjectTrackingCategoryRenderSettings& InSettings)
{
	// If nothing changed, no need to save the default settings or update rendering
	if (FObjectTrackingCategoryRenderSettings::StaticStruct()->CompareScriptStruct(&GetCategoryRenderSettings(InCategory), &InSettings, PPF_None))
	{
		return;
	}

	CategoryRenderSettings.Add(InCategory, InSettings);
	bRenderSettingsDirty = true;
	FilterChangeSerial++;
}

void FObjectTrackingSpatialPlotViewExtender::SaveCategoryRenderSettings()
{
	// Stay dirty when the write fails so a later save (e.g. OnEndSession) retries.
	if (bRenderSettingsDirty && UE::ObjectTrackingInsights::RenderSettings::Save(CategoryRenderSettings))
	{
		bRenderSettingsDirty = false;
	}
}

void FObjectTrackingSpatialPlotViewExtender::ResetAllCategoryRenderSettings()
{
	if (CategoryRenderSettings.IsEmpty())
	{
		return;
	}
	CategoryRenderSettings.Empty();
	bRenderSettingsDirty = true;
	FilterChangeSerial++;
	SaveCategoryRenderSettings();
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

void FObjectTrackingSpatialPlotViewExtender::EnumeratePropertyKeys(
	TFunctionRef<void(const TCHAR*, TConstArrayView<const TCHAR*>, bool)> InCallback) const
{
	if (ObjectTrackingProvider && AnalysisSession)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		ObjectTrackingProvider->EnumeratePropertyKeys(InCallback);
	}
}

bool FObjectTrackingSpatialPlotViewExtender::IsPropertyValueVisible(const FStringView InKey, const FStringView InValue) const
{
	return !HiddenPropertyValues.ContainsByPredicate([&InKey, &InValue](const FHiddenPropertyValue& Hidden)
	{
		return InKey.Equals(Hidden.Key, ESearchCase::CaseSensitive) && InValue.Equals(Hidden.Value, ESearchCase::CaseSensitive);
	});
}

void FObjectTrackingSpatialPlotViewExtender::SetPropertyValueVisible(const FStringView InKey, const FStringView InValue, bool bInVisible)
{
	if (bInVisible)
	{
		HiddenPropertyValues.RemoveAllSwap([&InKey, &InValue](const FHiddenPropertyValue& Hidden)
		{
			return InKey.Equals(Hidden.Key, ESearchCase::CaseSensitive) && InValue.Equals(Hidden.Value, ESearchCase::CaseSensitive);
		});
	}
	else if (IsPropertyValueVisible(InKey, InValue))
	{
		HiddenPropertyValues.Add(FHiddenPropertyValue{ FString(InKey), FString(InValue) });
	}
	FilterChangeSerial++;
}

void FObjectTrackingSpatialPlotViewExtender::SetAllPropertyValuesVisible(const FStringView InKey)
{
	const int32 NumRemoved = HiddenPropertyValues.RemoveAllSwap([&InKey](const FHiddenPropertyValue& Hidden)
	{
		return InKey.Equals(Hidden.Key, ESearchCase::CaseSensitive);
	});
	if (NumRemoved > 0)
	{
		FilterChangeSerial++;
	}
}

uint32 FObjectTrackingSpatialPlotViewExtender::GetCurrentPropertyValueObjectCount(const TCHAR* const InKey, const TCHAR* const InValue) const
{
	const FCurrentPropertyKeyCounts* const KeyCounts = CurrentPropertyCounts.Find(InKey);
	return KeyCounts ? KeyCounts->ValueObjectCounts.FindRef(InValue) : 0;
}

uint32 FObjectTrackingSpatialPlotViewExtender::GetCurrentPropertyKeyObjectCount(const TCHAR* const InKey) const
{
	const FCurrentPropertyKeyCounts* const KeyCounts = CurrentPropertyCounts.Find(InKey);
	return KeyCounts ? KeyCounts->ObjectCount : 0;
}

bool FObjectTrackingSpatialPlotViewExtender::IsObjectVisible(uint64 InWorldId, uint64 InObjectId, const TCHAR* InCategory, double InTime) const
{
	if (!IsCategoryVisibleByName(InCategory))
	{
		return false;
	}

	if (HiddenPropertyValues.IsEmpty())
	{
		return true;
	}

	// Hidden when one of the object's current property values is hidden.
	bool bVisible = true;
	ObjectTrackingProvider->EnumerateObjectPropertiesAtTime(InWorldId, InObjectId, InTime, [this, &bVisible](const FTrackedObjectProperty& Property)
	{
		bVisible &= !IsPropertyHidden(Property);
	});
	return bVisible;
}

bool FObjectTrackingSpatialPlotViewExtender::IsPropertyHidden(const FTrackedObjectProperty& InProperty) const
{
	// Compare against the raw session strings to avoid allocating FStrings
	return HiddenPropertyValues.ContainsByPredicate([&InProperty](const FHiddenPropertyValue& Hidden)
	{
		return FCString::Strcmp(*Hidden.Key, InProperty.Key) == 0 && FCString::Strcmp(*Hidden.Value, InProperty.Value) == 0;
	});
}

void FObjectTrackingSpatialPlotViewExtender::EnumerateMarkerProperties(uint64 InMarkerId,
	TFunctionRef<void(const FTrackedObjectProperty&)> InCallback) const
{
	const uint64 SourceIndex = InMarkerId - 1;
	if (!ObjectTrackingProvider || !AnalysisSession || SourceIndex >= static_cast<uint64>(MarkerSources.Num()))
	{
		return;
	}

	const FMarkerSource& Source = MarkerSources[static_cast<int32>(SourceIndex)];
	if (Source.ObjectId == 0)
	{
		return; // Event marker
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
	ObjectTrackingProvider->EnumerateObjectPropertiesAtTime(Source.WorldId, Source.ObjectId, MarkerSourcesTime, InCallback);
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
