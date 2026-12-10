// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Logging/LogVerbosity.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/EnumClassFlags.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "VisualLogger/VisualLoggerDefines.h"

#include "VisualLoggerScriptingTypes.generated.h"

struct FVisualLogEntry;

/**
 * Script mirror of ELogVerbosity::Type, which is not reflected.
 * ELogVerbosity::All reads back as VeryVerbose.
 */
UENUM()
enum class EVisualLoggerVerbosity : uint8
{
	NoLogging = 0,
	Fatal,
	Error,
	Warning,
	Display,
	Log,
	Verbose,
	VeryVerbose,
};

static_assert(static_cast<uint8>(EVisualLoggerVerbosity::NoLogging) == ELogVerbosity::NoLogging
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::Fatal) == ELogVerbosity::Fatal
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::Error) == ELogVerbosity::Error
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::Warning) == ELogVerbosity::Warning
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::Display) == ELogVerbosity::Display
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::Log) == ELogVerbosity::Log
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::Verbose) == ELogVerbosity::Verbose
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::VeryVerbose) == ELogVerbosity::VeryVerbose
	, "EVisualLoggerVerbosity must mirror ELogVerbosity::Type");
static_assert(static_cast<uint8>(EVisualLoggerVerbosity::VeryVerbose) == ELogVerbosity::All, "ELogVerbosity::All is expected to alias VeryVerbose");

/** Script mirror of EVisualLoggerShapeElement, which stays unreflected in the header every UE_VLOG user includes. */
UENUM()
enum class EVisualLoggerShapeType : uint8
{
	Invalid = 0,
	SinglePoint,
	Sphere,
	WireSphere,
	Segment,
	Path,
	Box,
	WireBox,
	Cone,
	WireCone,
	Cylinder,
	WireCylinder,
	Capsule,
	WireCapsule,
	Polygon,
	Mesh,
	NavAreaMesh,
	Arrow,
	Circle,
	WireCircle,
	CoordinateSystem,
	WorldText,
};

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED
namespace UE::VisualLogger
{
	/**
	 * Strips the break-on-log and set-color bits (ELogVerbosity::VerbosityMask).
	 * All maps to VeryVerbose, which it aliases.
	 */
	ENGINE_API EVisualLoggerVerbosity ToScriptVerbosity(ELogVerbosity::Type Verbosity);
	/**
	 * The plain cast back.
	 * The result carries no break-on-log or set-color bits.
	 */
	ENGINE_API ELogVerbosity::Type FromScriptVerbosity(EVisualLoggerVerbosity Verbosity);
}
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED

/** What the Visual Logger is recording right now. */
USTRUCT()
struct FVisualLoggerRecordingState
{
	GENERATED_BODY()

	/** Entries are collected and sent to the registered devices. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRecording = false;

	/** Entries are being written to a .bvlog file under the project's Logs directory. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRecordingToFile = false;

	/** Entries are being sent to the Insights trace (Rewind Debugger). */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRecordingToTrace = false;

	/** Status mirror of the server-side recording started by the ToggleAILogging cheat; cannot be started from here. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRecordingOnServer = false;

	/** Every write is dropped while the engine's AI logging is disabled. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsLoggingDisabled = false;

	/**
	 * Whether this build records Visual Logger entries to the recorder's devices and files, which is UE_DEBUG_RECORDING_USING_VLOG.
	 * That is off in Shipping and Test builds and where UE_DEBUG_RECORDING_ENABLED is off.
	 * The Insights trace path needs UE_DEBUG_RECORDING_ENABLED only.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRecordingSupported = false;

	/** Whether owner names carry a run prefix and object id, so one object gets a distinct row per play session. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bUseUniqueLogNames = false;

	/**
	 * Absolute path of the file the last stopped file recording wrote: its final name, or the temporary name under Logs when the rename failed.
	 * Empty before any recording stopped, while one is running, and after a recording that wrote nothing, had no file, or failed to write.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FString LastSavedFilePath;
};

/** Outcome of stopping a file recording. */
USTRUCT()
struct FVisualLoggerFileRecordingResult
{
	GENERATED_BODY()

	/** Absolute path of the written file: its final name, or the temporary name under Logs when the rename failed; empty when nothing was written. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FilePath;

	/** False when no entry was recorded, in which case the empty file was deleted, and when writing the file failed. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bFileWritten = false;
};

/** A text line of a recorded entry. */
USTRUCT()
struct FVisualLoggerLogLineInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Category;

	UPROPERTY(meta = (PythonReadOnly))
	EVisualLoggerVerbosity Verbosity = EVisualLoggerVerbosity::NoLogging;

	UPROPERTY(meta = (PythonReadOnly))
	FString Line;

	UPROPERTY(meta = (PythonReadOnly))
	FColor Color = FColor::White;

	/**
	 * Writer-defined tag of the line; None when unset.
	 * Extensions get it on a line selection only inside the selected FLogEntryItem.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FName TagName;

	/**
	 * Writer-defined value of the line; 0 when unset.
	 * The Log Visualizer passes it to every extension's OnLogLineSelectionChanged.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int64 UserData = 0;

	/** Links the line to the shapes logged with it; -1 when unset. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 UniqueId = INDEX_NONE;

	UPROPERTY(meta = (PythonReadOnly))
	bool bMonospace = false;
};

/**
 * A shape of a recorded entry.
 * Points keep the writer's packing per Type:
 * Segment, Path, Polygon: the points.
 * Box, WireBox: min and max pairs, one pair per box, Transform applies.
 * Cone, WireCone: origin, direction, (length, angle width, angle height).
 * Cylinder, WireCylinder: start, end, (radius, thickness, 0).
 * Capsule, WireCapsule: base, (half height, radius, rotation X), (rotation Y, Z, W).
 * Circle, WireCircle: center, up axis, (radius, 0, 0).
 * Arrow: start, end, Param is the head size.
 * Mesh: (vertex count, face count, 0), the vertices, then index triples as vectors.
 * NavAreaMesh: (min Z, max Z, 0), then the convex points.
 * CoordinateSystem: location, the forward direction (FRotator::Vector(), so roll is not kept), (scale, 0, 0).
 * SinglePoint, Sphere, WireSphere: the center, Param is the radius.
 * WorldText: the location, Description is the text.
 */
USTRUCT()
struct FVisualLoggerShapeInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Category;

	UPROPERTY(meta = (PythonReadOnly))
	EVisualLoggerVerbosity Verbosity = EVisualLoggerVerbosity::NoLogging;

	UPROPERTY(meta = (PythonReadOnly))
	EVisualLoggerShapeType Type = EVisualLoggerShapeType::Invalid;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVector> Points;

	/** Set only by FVisualLogEntry::AddBox; identity for every other shape, boxes added through AddBoxes included. */
	UPROPERTY(meta = (PythonReadOnly))
	FMatrix Transform = FMatrix::Identity;

	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	UPROPERTY(meta = (PythonReadOnly))
	FColor Color = FColor::White;

	/** Thickness, radius or arrow head size, by Type, in the whole units the writer stored. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Param = 0;

	/** Links the shape to the line logged with it; -1 when unset. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 UniqueId = INDEX_NONE;
};

/**
 * An event of a recorded entry.
 * Counter is how many times it fired in the entry, Tags how many times per tag.
 */
USTRUCT()
struct FVisualLoggerEventInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	UPROPERTY(meta = (PythonReadOnly))
	EVisualLoggerVerbosity Verbosity = EVisualLoggerVerbosity::NoLogging;

	UPROPERTY(meta = (PythonReadOnly))
	TMap<FName, int32> Tags;

	UPROPERTY(meta = (PythonReadOnly))
	int32 Counter = 0;

	/**
	 * Writer-defined value of the event, as on a log line; 0 when unset.
	 * The Log Visualizer lists the event as a line carrying it.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int64 UserData = 0;

	/** Writer-defined tag of the event, as on a log line; None when unset. */
	UPROPERTY(meta = (PythonReadOnly))
	FName TagName;
};

/**
 * One key and value of a status snapshot.
 * CategoryPath joins the nested category names with '/'.
 * A line with no '|' key separator is kept whole as Key, with an empty Value.
 */
USTRUCT()
struct FVisualLoggerStatusEntry
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FString CategoryPath;

	UPROPERTY(meta = (PythonReadOnly))
	FString Key;

	UPROPERTY(meta = (PythonReadOnly))
	FString Value;
};

/** A histogram sample of a recorded entry. */
USTRUCT()
struct FVisualLoggerHistogramSampleInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Category;

	UPROPERTY(meta = (PythonReadOnly))
	EVisualLoggerVerbosity Verbosity = EVisualLoggerVerbosity::NoLogging;

	UPROPERTY(meta = (PythonReadOnly))
	FName GraphName;

	UPROPERTY(meta = (PythonReadOnly))
	FName DataName;

	UPROPERTY(meta = (PythonReadOnly))
	FVector2D Sample = FVector2D::ZeroVector;
};

/**
 * Optional parts of an entry that FVisualLoggerEntryInfo::FromEntry converts.
 * The parts left out stay empty.
 */
enum class EVisualLoggerEntryParts : uint8
{
	None = 0,
	Shapes = 1 << 0,
	Status = 1 << 1,
	Histograms = 1 << 2,
	All = Shapes | Status | Histograms
};
ENUM_CLASS_FLAGS(EVisualLoggerEntryParts);

/** Everything one owner recorded at one time stamp. */
USTRUCT()
struct FVisualLoggerEntryInfo
{
	GENERATED_BODY()

	/** Seconds on the recorder's timeline (since the editor's base time in the editor, world time otherwise). */
	UPROPERTY(meta = (PythonReadOnly))
	double TimeStamp = -1.0;

	/** The owner's world time when the entry was created. */
	UPROPERTY(meta = (PythonReadOnly))
	double WorldTimeStamp = -1.0;

	/** The owner's location when the entry was created; meaningful only when bLocationValid. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Location = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	bool bLocationValid = false;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerLogLineInfo> LogLines;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerShapeInfo> Shapes;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerEventInfo> Events;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerStatusEntry> Status;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVisualLoggerHistogramSampleInfo> Histograms;

	/**
	 * Tags of the opaque data blocks the entry carries.
	 * The payloads are not exposed.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> DataBlockTags;

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED
	/**
	 * The script mirror of Entry.
	 * Shapes, status and histograms are converted only when Parts names them, and left empty otherwise.
	 */
	static ENGINE_API FVisualLoggerEntryInfo FromEntry(const FVisualLogEntry& Entry, EVisualLoggerEntryParts Parts = EVisualLoggerEntryParts::All);
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED
};
