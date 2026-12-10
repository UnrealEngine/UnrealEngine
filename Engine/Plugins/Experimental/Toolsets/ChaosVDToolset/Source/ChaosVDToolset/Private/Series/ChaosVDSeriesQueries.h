// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Series/ChaosVDSeriesSources.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FJsonValue;
struct FChaosVDRecording;

/** Discovery and series queries over a recording, independent of how it was loaded. */
namespace UE::ChaosVDToolset::Series
{
	/**
	 * Lists the paths that exist in the requested range, with their type and the number of frames that carry them.
	 * Array elements are listed once with [*] in place of the index; array paths carry MaxElements.
	 * @param ValuesAtFrame  Solver frame whose leaf values to include under ValuesAtFrame. INDEX_NONE includes none.
	 * @param SourceFilter   Comma separated case-insensitive substrings of source names to keep. Empty keeps all.
	 * @return {"bComplete", "FrameRange", "Paths": [{"Path", "Type", "FramesPresent", "MaxElements"?}], "Undecoded": [],
	 *         "ValuesAtFrame"?: {}, "bValuesTruncated"?} or {"Error"} when the solver does not exist.
	 */
	TSharedRef<FJsonObject> DescribeData(FChaosVDRecording& Recording, const FWalkRequest& Request, bool bComplete, int32 ValuesAtFrame, const FString& SourceFilter);

	/**
	 * Returns the requested paths per frame. Frame.* paths are context: rows are emitted on frames where at least one
	 * other requested path resolves, or on every frame when only Frame.* paths are requested.
	 * @param bOnlyChanges  Emit the first row, then only rows where a value differs from the last emitted row.
	 * @param Tolerance     Numbers closer than this count as unchanged.
	 * @param MaxRows       Rows returned inline. <= 0 returns all. Every row is appended to OutAllRows.
	 * @return {"bComplete", "FrameRange", "RowCount", "Rows": [{"SolverFrame", "ServerFrame", "bResim", "Values": {},
	 *         "Stale": []}], "UnknownPaths": [{"Path", "Suggestions"}], "Undecoded": [], "ResimFrames": []} or {"Error"}
	 */
	TSharedRef<FJsonObject> QuerySeries(FChaosVDRecording& Recording, const FWalkRequest& Request, const TArray<FString>& Paths,
		bool bOnlyChanges, double Tolerance, int32 MaxRows, bool bComplete, TArray<TSharedPtr<FJsonValue>>& OutAllRows);

	/**
	 * Aligns two walks by server frame and compares the requested paths. Each side uses a server frame's first
	 * non-resimulated sample. Frames without a server frame are counted in UnalignedFrames, never paired.
	 * Rows over tolerance are returned inline (up to MaxRows); every aligned row is appended to OutAllRows.
	 * @return {"bComplete", "AlignedFrameCount", "FramesOverTolerance", "MaxDiff": {path: {"Value", "ServerFrame"}},
	 *         "UnalignedFrames": {"A", "B"}, "ResimServerFramesB": [], "Rows": [{"ServerFrame", "A", "B", "Diff"}]} or {"Error"}
	 */
	TSharedRef<FJsonObject> CompareSeries(FChaosVDRecording& A, const FWalkRequest& RequestA, FChaosVDRecording& B, const FWalkRequest& RequestB,
		const TArray<FString>& Paths, double Tolerance, int32 MaxRows, bool bComplete, TArray<TSharedPtr<FJsonValue>>& OutAllRows);

	/** Resolves a full path such as "ExtraData.BagProbe.ChaosVDProbeValues.Bools.bFalling" against a frame's sources.
	 * OutSource receives the source name the path belongs to. Null when the path does not resolve. */
	TSharedPtr<FJsonValue> ResolvePathInFrame(const FSourceFrame& Frame, const FString& Path, FString* OutSource = nullptr);

	/** JSON array of undecoded entries: [{"Source", "TypePath", "Reason"}]. */
	TArray<TSharedPtr<FJsonValue>> UndecodedToJson(const TArray<FUndecodedEntry>& Undecoded);
}
