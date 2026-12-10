// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualLogger/VisualLoggerScriptingTypes.h"

#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VisualLoggerScriptingTypes)

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Invalid) == static_cast<uint8>(EVisualLoggerShapeElement::Invalid)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::SinglePoint) == static_cast<uint8>(EVisualLoggerShapeElement::SinglePoint)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Sphere) == static_cast<uint8>(EVisualLoggerShapeElement::Sphere)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WireSphere) == static_cast<uint8>(EVisualLoggerShapeElement::WireSphere)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Segment) == static_cast<uint8>(EVisualLoggerShapeElement::Segment)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Path) == static_cast<uint8>(EVisualLoggerShapeElement::Path)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Box) == static_cast<uint8>(EVisualLoggerShapeElement::Box)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WireBox) == static_cast<uint8>(EVisualLoggerShapeElement::WireBox)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Cone) == static_cast<uint8>(EVisualLoggerShapeElement::Cone)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WireCone) == static_cast<uint8>(EVisualLoggerShapeElement::WireCone)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Cylinder) == static_cast<uint8>(EVisualLoggerShapeElement::Cylinder)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WireCylinder) == static_cast<uint8>(EVisualLoggerShapeElement::WireCylinder)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Capsule) == static_cast<uint8>(EVisualLoggerShapeElement::Capsule)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WireCapsule) == static_cast<uint8>(EVisualLoggerShapeElement::WireCapsule)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Polygon) == static_cast<uint8>(EVisualLoggerShapeElement::Polygon)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Mesh) == static_cast<uint8>(EVisualLoggerShapeElement::Mesh)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::NavAreaMesh) == static_cast<uint8>(EVisualLoggerShapeElement::NavAreaMesh)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Arrow) == static_cast<uint8>(EVisualLoggerShapeElement::Arrow)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::Circle) == static_cast<uint8>(EVisualLoggerShapeElement::Circle)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WireCircle) == static_cast<uint8>(EVisualLoggerShapeElement::WireCircle)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::CoordinateSystem) == static_cast<uint8>(EVisualLoggerShapeElement::CoordinateSystem)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");
static_assert(static_cast<uint8>(EVisualLoggerShapeType::WorldText) == static_cast<uint8>(EVisualLoggerShapeElement::WorldText)
	, "EVisualLoggerShapeType must mirror EVisualLoggerShapeElement");

namespace UE::VisualLogger
{
	EVisualLoggerVerbosity ToScriptVerbosity(const ELogVerbosity::Type Verbosity)
	{
		// All aliases VeryVerbose; the verbosity mask strips the break-on-log and set-color bits
		return static_cast<EVisualLoggerVerbosity>(static_cast<uint8>(Verbosity & ELogVerbosity::VerbosityMask));
	}

	ELogVerbosity::Type FromScriptVerbosity(const EVisualLoggerVerbosity Verbosity)
	{
		return static_cast<ELogVerbosity::Type>(static_cast<uint8>(Verbosity));
	}
}

namespace UE::VisualLogger::Private
{
	EVisualLoggerShapeType ToScriptShapeType(const EVisualLoggerShapeElement Type)
	{
		switch (Type)
		{
		case EVisualLoggerShapeElement::Invalid: return EVisualLoggerShapeType::Invalid;
		case EVisualLoggerShapeElement::SinglePoint: return EVisualLoggerShapeType::SinglePoint;
		case EVisualLoggerShapeElement::Sphere: return EVisualLoggerShapeType::Sphere;
		case EVisualLoggerShapeElement::WireSphere: return EVisualLoggerShapeType::WireSphere;
		case EVisualLoggerShapeElement::Segment: return EVisualLoggerShapeType::Segment;
		case EVisualLoggerShapeElement::Path: return EVisualLoggerShapeType::Path;
		case EVisualLoggerShapeElement::Box: return EVisualLoggerShapeType::Box;
		case EVisualLoggerShapeElement::WireBox: return EVisualLoggerShapeType::WireBox;
		case EVisualLoggerShapeElement::Cone: return EVisualLoggerShapeType::Cone;
		case EVisualLoggerShapeElement::WireCone: return EVisualLoggerShapeType::WireCone;
		case EVisualLoggerShapeElement::Cylinder: return EVisualLoggerShapeType::Cylinder;
		case EVisualLoggerShapeElement::WireCylinder: return EVisualLoggerShapeType::WireCylinder;
		case EVisualLoggerShapeElement::Capsule: return EVisualLoggerShapeType::Capsule;
		case EVisualLoggerShapeElement::WireCapsule: return EVisualLoggerShapeType::WireCapsule;
		case EVisualLoggerShapeElement::Polygon: return EVisualLoggerShapeType::Polygon;
		case EVisualLoggerShapeElement::Mesh: return EVisualLoggerShapeType::Mesh;
		case EVisualLoggerShapeElement::NavAreaMesh: return EVisualLoggerShapeType::NavAreaMesh;
		case EVisualLoggerShapeElement::Arrow: return EVisualLoggerShapeType::Arrow;
		case EVisualLoggerShapeElement::Circle: return EVisualLoggerShapeType::Circle;
		case EVisualLoggerShapeElement::WireCircle: return EVisualLoggerShapeType::WireCircle;
		case EVisualLoggerShapeElement::CoordinateSystem: return EVisualLoggerShapeType::CoordinateSystem;
		case EVisualLoggerShapeElement::WorldText: return EVisualLoggerShapeType::WorldText;
		default:
		{
			// the value comes from a file, so it is a warning, not an assertion; once per value, as every entry of the file repeats it
			static bool bWarnedForValue[TNumericLimits<uint8>::Max() + 1] = {};
			bool& bWarned = bWarnedForValue[static_cast<uint8>(Type)];
			if (!bWarned)
			{
				bWarned = true;
				UE_LOGF(LogVisual, Warning, "EVisualLoggerShapeElement %u, found while reading an entry, has no EVisualLoggerShapeType mirror"
					, static_cast<uint32>(Type));
			}
			return EVisualLoggerShapeType::Invalid;
		}
		}
	}

	FVisualLoggerLogLineInfo ToScriptLogLine(const FVisualLogLine& Line)
	{
		FVisualLoggerLogLineInfo Info;
		Info.Category = Line.Category;
		Info.Verbosity = ToScriptVerbosity(Line.Verbosity);
		Info.Line = Line.Line;
		Info.Color = Line.Color;
		Info.TagName = Line.TagName;
		Info.UserData = Line.UserData;
		Info.UniqueId = Line.UniqueId;
		Info.bMonospace = Line.bMonospace;
		return Info;
	}

	FVisualLoggerShapeInfo ToScriptShape(const FVisualLogShapeElement& Element)
	{
		FVisualLoggerShapeInfo Info;
		Info.Category = Element.Category;
		Info.Verbosity = ToScriptVerbosity(Element.Verbosity);
		Info.Type = ToScriptShapeType(Element.GetType());
		Info.Points = Element.Points;
		Info.Transform = Element.TransformationMatrix;
		Info.Description = Element.Description;
		Info.Color = Element.GetFColor();
		// Thickness, Radius and Mag share the storage
		Info.Param = Element.Thickness;
		Info.UniqueId = Element.UniqueId;
		return Info;
	}

	FVisualLoggerEventInfo ToScriptEvent(const FVisualLogEvent& Event)
	{
		FVisualLoggerEventInfo Info;
		Info.Name = Event.Name;
		Info.Description = Event.UserFriendlyDesc;
		Info.Verbosity = ToScriptVerbosity(Event.Verbosity);
		Info.Tags = Event.EventTags;
		Info.Counter = Event.Counter;
		Info.UserData = Event.UserData;
		Info.TagName = Event.TagName;
		return Info;
	}

	FVisualLoggerHistogramSampleInfo ToScriptHistogramSample(const FVisualLogHistogramSample& Sample)
	{
		FVisualLoggerHistogramSampleInfo Info;
		Info.Category = Sample.Category;
		Info.Verbosity = ToScriptVerbosity(Sample.Verbosity);
		Info.GraphName = Sample.GraphName;
		Info.DataName = Sample.DataName;
		Info.Sample = Sample.SampleValue;
		return Info;
	}

	/** Flattens Category and its children into OutEntries, prefixing each key with the path down from ParentPath. */
	void AppendScriptStatus(const FVisualLogStatusCategory& Category, const FString& ParentPath, TArray<FVisualLoggerStatusEntry>& OutEntries)
	{
		const FString Path = ParentPath.IsEmpty() ? Category.Category : ParentPath + TEXT("/") + Category.Category;
		for (int32 Index = 0; Index < Category.Data.Num(); ++Index)
		{
			FVisualLoggerStatusEntry& Entry = OutEntries.AddDefaulted_GetRef();
			Entry.CategoryPath = Path;
			// a line without the key separator is kept whole as the key, which the status view drops
			if (!Category.GetDesc(Index, Entry.Key, Entry.Value))
			{
				Entry.Key = Category.Data[Index];
				Entry.Value.Reset();
			}
		}
		for (const FVisualLogStatusCategory& Child : Category.Children)
		{
			AppendScriptStatus(Child, Path, OutEntries);
		}
	}
}

FVisualLoggerEntryInfo FVisualLoggerEntryInfo::FromEntry(const FVisualLogEntry& Entry, const EVisualLoggerEntryParts Parts)
{
	using namespace UE::VisualLogger::Private;

	FVisualLoggerEntryInfo Info;
	Info.TimeStamp = Entry.TimeStamp;
	Info.WorldTimeStamp = Entry.WorldTimeStamp;
	Info.Location = Entry.Location;
	Info.bLocationValid = Entry.bIsLocationValid;
	Info.LogLines.Reserve(Entry.LogLines.Num());
	for (const FVisualLogLine& Line : Entry.LogLines)
	{
		Info.LogLines.Add(ToScriptLogLine(Line));
	}
	if (EnumHasAnyFlags(Parts, EVisualLoggerEntryParts::Shapes))
	{
		Info.Shapes.Reserve(Entry.ElementsToDraw.Num());
		for (const FVisualLogShapeElement& Element : Entry.ElementsToDraw)
		{
			Info.Shapes.Add(ToScriptShape(Element));
		}
	}
	Info.Events.Reserve(Entry.Events.Num());
	for (const FVisualLogEvent& Event : Entry.Events)
	{
		Info.Events.Add(ToScriptEvent(Event));
	}
	if (EnumHasAnyFlags(Parts, EVisualLoggerEntryParts::Status))
	{
		for (const FVisualLogStatusCategory& Category : Entry.Status)
		{
			AppendScriptStatus(Category, FString(), Info.Status);
		}
	}
	if (EnumHasAnyFlags(Parts, EVisualLoggerEntryParts::Histograms))
	{
		Info.Histograms.Reserve(Entry.HistogramSamples.Num());
		for (const FVisualLogHistogramSample& Sample : Entry.HistogramSamples)
		{
			Info.Histograms.Add(ToScriptHistogramSample(Sample));
		}
	}
	Info.DataBlockTags.Reserve(Entry.DataBlocks.Num());
	for (const FVisualLogDataBlock& Block : Entry.DataBlocks)
	{
		Info.DataBlockTags.Add(Block.TagName);
	}
	return Info;
}
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED
