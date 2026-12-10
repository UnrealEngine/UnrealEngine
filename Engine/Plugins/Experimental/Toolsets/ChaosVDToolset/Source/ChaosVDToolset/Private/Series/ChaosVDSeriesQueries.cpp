// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Series/ChaosVDSeriesQueries.h"

#include "ChaosVDRecording.h"
#include "Containers/SortedMap.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Series/ChaosVDSeriesPaths.h"

namespace UE::ChaosVDToolset::Series
{
	namespace QueryPrivate
	{
		TArray<FString> SplitFilter(const FString& Filter)
		{
			TArray<FString> Parts;
			Filter.ParseIntoArrayWS(Parts, TEXT(","));
			return Parts;
		}

		bool SourceWanted(const TArray<FString>& Filters, const FString& Source)
		{
			if (Filters.IsEmpty())
			{
				return true;
			}
			for (const FString& Filter : Filters)
			{
				if (Source.Contains(Filter, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
			return false;
		}

		/** ValuesAtFrame shows this many elements of each array. */
		constexpr int32 MaxValuesPerArray = 3;

		/** Whether any array index in the path is MinIndex or more. */
		bool HasArrayIndexAtLeast(const FString& Path, int32 MinIndex)
		{
			for (int32 Index = 0; Index < Path.Len(); ++Index)
			{
				if (Path[Index] != TEXT('['))
				{
					continue;
				}
				int32 Close = Index + 1;
				int32 Value = 0;
				while (Close < Path.Len() && FChar::IsDigit(Path[Close]))
				{
					Value = Value * 10 + (Path[Close] - TEXT('0'));
					++Close;
				}
				if (Close > Index + 1 && Value >= MinIndex)
				{
					return true;
				}
			}
			return false;
		}

		/** Replaces every array index in a path with [*], so "A[3].B" becomes "A[*].B". */
		FString CollapseArrayIndices(const FString& Path)
		{
			FString Result;
			Result.Reserve(Path.Len());
			for (int32 Index = 0; Index < Path.Len(); ++Index)
			{
				Result.AppendChar(Path[Index]);
				if (Path[Index] == TEXT('['))
				{
					int32 Close = Index + 1;
					while (Close < Path.Len() && FChar::IsDigit(Path[Close]))
					{
						++Close;
					}
					if (Close > Index + 1 && Close < Path.Len() && Path[Close] == TEXT(']'))
					{
						Result.AppendChar(TEXT('*'));
						Index = Close - 1;
					}
				}
			}
			return Result;
		}

		TSharedRef<FJsonValue> RangeJson(int32 First, int32 Last)
		{
			TArray<TSharedPtr<FJsonValue>> Range;
			Range.Add(MakeShared<FJsonValueNumber>(First));
			Range.Add(MakeShared<FJsonValueNumber>(Last));
			return MakeShared<FJsonValueArray>(Range);
		}
	}

	TSharedPtr<FJsonValue> ResolvePathInFrame(const FSourceFrame& Frame, const FString& Path, FString* OutSource)
	{
		const FString* BestSource = nullptr;
		const TSharedRef<FJsonObject>* BestObject = nullptr;
		for (const TPair<FString, TSharedRef<FJsonObject>>& Source : Frame.Sources)
		{
			const bool bMatches = Path == Source.Key || (Path.StartsWith(Source.Key, ESearchCase::CaseSensitive) && Path.Len() > Source.Key.Len() && Path[Source.Key.Len()] == TEXT('.'));
			if (bMatches && (!BestSource || Source.Key.Len() > BestSource->Len()))
			{
				BestSource = &Source.Key;
				BestObject = &Source.Value;
			}
		}

		if (!BestSource)
		{
			return nullptr;
		}

		if (OutSource)
		{
			*OutSource = *BestSource;
		}

		if (Path.Len() == BestSource->Len())
		{
			return MakeShared<FJsonValueObject>(*BestObject);
		}
		return FindPathValue(*BestObject, Path.RightChop(BestSource->Len() + 1));
	}

	namespace QueryPrivate
	{
		constexpr int32 MaxListedResimFrames = 50;

		/** [{"Path", "Suggestions"}] for every requested path that never resolved, with up to five known paths of the same source. */
		TArray<TSharedPtr<FJsonValue>> MakeUnknownPathsJson(const TArray<FString>& Paths, const TSet<FString>& Resolved, const TOptional<FSourceFrame>& LastFrame)
		{
			TArray<TSharedPtr<FJsonValue>> UnknownPaths;
			for (const FString& Path : Paths)
			{
				if (Resolved.Contains(Path))
				{
					continue;
				}

				FString FirstSegment;
				Path.Split(TEXT("."), &FirstSegment, nullptr);
				FirstSegment = FirstSegment.IsEmpty() ? Path : FirstSegment;

				TArray<FString> Candidates;
				if (LastFrame.IsSet())
				{
					for (const TPair<FString, TSharedRef<FJsonObject>>& Source : LastFrame->Sources)
					{
						if (!Source.Key.StartsWith(FirstSegment))
						{
							continue;
						}
						TArray<FPathLeaf> Leaves;
						FlattenPaths(Source.Key, Source.Value, Leaves);
						for (const FPathLeaf& Leaf : Leaves)
						{
							Candidates.Add(Leaf.Path);
						}
					}
				}

				auto SharedPrefixLength = [&Path](const FString& Candidate)
				{
					int32 Length = 0;
					while (Length < Path.Len() && Length < Candidate.Len() && Path[Length] == Candidate[Length])
					{
						++Length;
					}
					return Length;
				};
				Candidates.StableSort([&SharedPrefixLength](const FString& A, const FString& B) { return SharedPrefixLength(A) > SharedPrefixLength(B); });

				TArray<TSharedPtr<FJsonValue>> Suggestions;
				for (int32 Index = 0; Index < FMath::Min(Candidates.Num(), 5); ++Index)
				{
					Suggestions.Add(MakeShared<FJsonValueString>(Candidates[Index]));
				}

				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("Path"), Path);
				Entry->SetArrayField(TEXT("Suggestions"), Suggestions);
				UnknownPaths.Add(MakeShared<FJsonValueObject>(Entry));
			}
			return UnknownPaths;
		}

		/** The request with only the sources the paths need, unless the caller already narrowed it. */
		FWalkRequest WithWantedSourcesFromPaths(const FWalkRequest& Request, const TArray<FString>& Paths)
		{
			FWalkRequest Narrowed = Request;
			if (Narrowed.WantedSources.IsEmpty())
			{
				for (const FString& Path : Paths)
				{
					if (Path.StartsWith(TEXT("Frame.")) || Path == TEXT("Frame"))
					{
						continue;
					}

					// Extra data is narrowed to its category, so a mistyped struct name still gets suggestions.
					TArray<FString> Segments;
					Path.ParseIntoArray(Segments, TEXT("."));
					Narrowed.WantedSources.Add(Segments.Num() >= 2 && Segments[0] == TEXT("ExtraData") ? Segments[0] + TEXT(".") + Segments[1] : Path);
				}
			}
			return Narrowed;
		}

		/** Adds the names of the stages a frame source lists under Stages[*].Name. */
		void CollectStageNames(const FSourceFrame& Frame, TSet<FString>& InOutNames)
		{
			const TSharedRef<FJsonObject>* FrameSource = Frame.Sources.Find(TEXT("Frame"));
			const TArray<TSharedPtr<FJsonValue>>* Stages = nullptr;
			if (FrameSource && (*FrameSource)->TryGetArrayField(TEXT("Stages"), Stages))
			{
				for (const TSharedPtr<FJsonValue>& Stage : *Stages)
				{
					FString Name;
					if (Stage->AsObject().IsValid() && Stage->AsObject()->TryGetStringField(TEXT("Name"), Name))
					{
						InOutNames.Add(Name);
					}
				}
			}
		}
	}

	TSharedRef<FJsonObject> QuerySeries(FChaosVDRecording& Recording, const FWalkRequest& InRequest, const TArray<FString>& Paths,
		bool bOnlyChanges, double Tolerance, int32 MaxRows, bool bComplete, TArray<TSharedPtr<FJsonValue>>& OutAllRows)
	{
		using namespace QueryPrivate;

		const FWalkRequest Request = WithWantedSourcesFromPaths(InRequest, Paths);
		const FString FramePrefix = TEXT("Frame.");
		const bool bHasDataPath = Paths.ContainsByPredicate([&FramePrefix](const FString& Path) { return !Path.StartsWith(FramePrefix); });
		int32 ResimFrameCount = 0;
		int32 FramesWithStage = 0;
		int32 StageNotFoundFrames = 0;
		TSet<FString> StageNames;

		TSet<FString> ResolvedOnce;
		TMap<FString, TSharedPtr<FJsonValue>> LastEmittedValues;
		bool bEmittedAny = false;
		TArray<TSharedPtr<FJsonValue>> InlineRows;
		TArray<TSharedPtr<FJsonValue>> ResimFrames;
		TOptional<FSourceFrame> LastFrame;
		int32 FirstFrameNumber = INDEX_NONE;
		int32 LastFrameNumber = INDEX_NONE;
		TArray<FUndecodedEntry> Undecoded;

		const bool bSolverFound = WalkFrames(Recording, Request,
			[&Request, &Paths, &FramePrefix, bHasDataPath, bOnlyChanges, Tolerance, MaxRows, &OutAllRows, &StageNames, &FramesWithStage,
				&StageNotFoundFrames, &ResimFrameCount, &ResimFrames, &ResolvedOnce, &LastEmittedValues, &bEmittedAny, &InlineRows, &LastFrame,
				&FirstFrameNumber, &LastFrameNumber](const FSourceFrame& Frame)
		{
			FirstFrameNumber = FirstFrameNumber == INDEX_NONE ? Frame.SolverFrame : FirstFrameNumber;
			LastFrameNumber = Frame.SolverFrame;
			LastFrame = Frame;

			if (!Request.Stage.IsEmpty())
			{
				CollectStageNames(Frame, StageNames);
				if (Frame.bStageFound)
				{
					++FramesWithStage;
				}
				else
				{
					++StageNotFoundFrames;
				}
			}

			if (Frame.bResim)
			{
				++ResimFrameCount;
				if (ResimFrames.Num() < MaxListedResimFrames)
				{
					const TSharedRef<FJsonObject> Resim = MakeShared<FJsonObject>();
					Resim->SetNumberField(TEXT("SolverFrame"), Frame.SolverFrame);
					Resim->SetNumberField(TEXT("ServerFrame"), Frame.ServerFrame);
					ResimFrames.Add(MakeShared<FJsonValueObject>(Resim));
				}
			}

			const TSharedRef<FJsonObject> Values = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> Stale;
			bool bHasDataValue = false;
			TMap<FString, TSharedPtr<FJsonValue>> FrameValues;

			for (const FString& Path : Paths)
			{
				FString Source;
				const TSharedPtr<FJsonValue> Value = ResolvePathInFrame(Frame, Path, &Source);
				if (!Value.IsValid())
				{
					continue;
				}

				ResolvedOnce.Add(Path);
				Values->SetField(Path, Value);
				FrameValues.Add(Path, Value);
				bHasDataValue |= !Path.StartsWith(FramePrefix);
				if (!Frame.WrittenThisFrame.Contains(Source))
				{
					Stale.Add(MakeShared<FJsonValueString>(Path));
				}
			}

			if (bHasDataPath && !bHasDataValue)
			{
				return;
			}

			if (bOnlyChanges && bEmittedAny)
			{
				bool bChanged = false;
				for (const FString& Path : Paths)
				{
					// Frame paths change on every frame, so when data paths are requested only the data paths count as changes.
					const bool bIsFramePath = Path.StartsWith(TEXT("Frame.")) || Path == TEXT("Frame");
					if (bHasDataPath && bIsFramePath)
					{
						continue;
					}
					if (ValuesDiffer(LastEmittedValues.FindRef(Path), FrameValues.FindRef(Path), Tolerance))
					{
						bChanged = true;
						break;
					}
				}
				if (!bChanged)
				{
					return;
				}
			}

			bEmittedAny = true;
			LastEmittedValues = MoveTemp(FrameValues);

			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("SolverFrame"), Frame.SolverFrame);
			Row->SetNumberField(TEXT("ServerFrame"), Frame.ServerFrame);
			Row->SetBoolField(TEXT("bResim"), Frame.bResim);
			Row->SetObjectField(TEXT("Values"), Values);
			Row->SetArrayField(TEXT("Stale"), Stale);

			const TSharedRef<FJsonValueObject> RowValue = MakeShared<FJsonValueObject>(Row);
			OutAllRows.Add(RowValue);
			if (MaxRows <= 0 || InlineRows.Num() < MaxRows)
			{
				InlineRows.Add(RowValue);
			}
		}, Undecoded);

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		if (!bSolverFound)
		{
			Result->SetStringField(TEXT("Error"), FString::Printf(TEXT("Solver %d is not in the recording."), Request.SolverId));
			return Result;
		}

		if (!Request.Stage.IsEmpty() && FramesWithStage == 0)
		{
			TArray<FString> SortedNames = StageNames.Array();
			SortedNames.Sort();
			Result->SetStringField(TEXT("Error"), FString::Printf(TEXT("No frame in range has a stage named '%s'. Stages present: %s."),
				*Request.Stage, SortedNames.IsEmpty() ? TEXT("none") : *FString::Join(SortedNames, TEXT(", "))));
			OutAllRows.Reset();
			return Result;
		}

		Result->SetBoolField(TEXT("bComplete"), bComplete);
		Result->SetField(TEXT("FrameRange"), RangeJson(FirstFrameNumber, LastFrameNumber));
		Result->SetNumberField(TEXT("RowCount"), OutAllRows.Num());
		Result->SetBoolField(TEXT("bTruncated"), InlineRows.Num() < OutAllRows.Num());
		Result->SetArrayField(TEXT("Rows"), InlineRows);
		Result->SetArrayField(TEXT("UnknownPaths"), MakeUnknownPathsJson(Paths, ResolvedOnce, LastFrame));
		Result->SetArrayField(TEXT("Undecoded"), UndecodedToJson(Undecoded));
		Result->SetNumberField(TEXT("ResimFrameCount"), ResimFrameCount);
		Result->SetBoolField(TEXT("bResimFramesTruncated"), ResimFrames.Num() < ResimFrameCount);
		Result->SetArrayField(TEXT("ResimFrames"), ResimFrames);
		if (!Request.Stage.IsEmpty())
		{
			Result->SetNumberField(TEXT("StageNotFoundFrames"), StageNotFoundFrames);
		}
		return Result;
	}

	namespace QueryPrivate
	{
		/** One side of a comparison: the first non-resimulated sample of each server frame. */
		struct FAlignedSide
		{
			TSortedMap<int32, TMap<FString, TSharedPtr<FJsonValue>>> ValuesByServerFrame;
			TArray<int32> ResimServerFrames;
			int32 UnalignedFrames = 0;
			TSet<FString> Resolved;
			TOptional<FSourceFrame> LastFrame;
			TArray<FUndecodedEntry> Undecoded;
			int32 FramesWithStage = 0;
			TSet<FString> StageNames;
		};

		bool IsFramePath(const FString& Path)
		{
			return Path == TEXT("Frame") || Path.StartsWith(TEXT("Frame."));
		}

		bool CollectAlignedSide(FChaosVDRecording& Recording, const FWalkRequest& Request, const TArray<FString>& Paths, FAlignedSide& Out)
		{
			const FString FramePrefix = TEXT("Frame.");
			return WalkFrames(Recording, WithWantedSourcesFromPaths(Request, Paths), [&Request, &Paths, &FramePrefix, &Out](const FSourceFrame& Frame)
			{
				Out.LastFrame = Frame;
				if (!Request.Stage.IsEmpty())
				{
					CollectStageNames(Frame, Out.StageNames);
					if (!Frame.bStageFound)
					{
						return;
					}
					++Out.FramesWithStage;
				}
				TMap<FString, TSharedPtr<FJsonValue>> Values;
				bool bHasDataValue = false;
				for (const FString& Path : Paths)
				{
					if (const TSharedPtr<FJsonValue> Value = ResolvePathInFrame(Frame, Path))
					{
						Values.Add(Path, Value);
						Out.Resolved.Add(Path);
						bHasDataValue |= !Path.StartsWith(FramePrefix);
					}
				}

				if (!bHasDataValue)
				{
					return;
				}

				if (Frame.ServerFrame == INDEX_NONE)
				{
					++Out.UnalignedFrames;
					return;
				}

				if (Frame.bResim)
				{
					Out.ResimServerFrames.AddUnique(Frame.ServerFrame);
					return;
				}

				if (!Out.ValuesByServerFrame.Contains(Frame.ServerFrame))
				{
					Out.ValuesByServerFrame.Add(Frame.ServerFrame, MoveTemp(Values));
				}
			}, Out.Undecoded);
		}

		TSharedRef<FJsonObject> ValuesJson(const TMap<FString, TSharedPtr<FJsonValue>>& Values)
		{
			const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Value : Values)
			{
				Json->SetField(Value.Key, Value.Value);
			}
			return Json;
		}
	}

	TSharedRef<FJsonObject> CompareSeries(FChaosVDRecording& A, const FWalkRequest& RequestA, FChaosVDRecording& B, const FWalkRequest& RequestB,
		const TArray<FString>& Paths, double Tolerance, int32 MaxRows, bool bComplete, TArray<TSharedPtr<FJsonValue>>& OutAllRows)
	{
		using namespace QueryPrivate;

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();

		if (!Paths.ContainsByPredicate([](const FString& Path) { return !IsFramePath(Path); }))
		{
			Result->SetStringField(TEXT("Error"), TEXT("Compare needs at least one data path, e.g. Particle.Pos.Z; Frame paths are only context."));
			return Result;
		}

		FAlignedSide SideA;
		FAlignedSide SideB;
		if (!CollectAlignedSide(A, RequestA, Paths, SideA) || !CollectAlignedSide(B, RequestB, Paths, SideB))
		{
			Result->SetStringField(TEXT("Error"), TEXT("A requested solver is not in its recording."));
			return Result;
		}

		auto StageNotFoundError = [](const FWalkRequest& Request, const FAlignedSide& Side) -> FString
		{
			if (Request.Stage.IsEmpty() || Side.FramesWithStage > 0)
			{
				return FString();
			}
			TArray<FString> SortedNames = Side.StageNames.Array();
			SortedNames.Sort();
			return FString::Printf(TEXT("No frame of solver %d in range has a stage named '%s'. Stages present: %s."),
				Request.SolverId, *Request.Stage, SortedNames.IsEmpty() ? TEXT("none") : *FString::Join(SortedNames, TEXT(", ")));
		};
		for (const FString& StageError : { StageNotFoundError(RequestA, SideA), StageNotFoundError(RequestB, SideB) })
		{
			if (!StageError.IsEmpty())
			{
				Result->SetStringField(TEXT("Error"), StageError);
				return Result;
			}
		}

		struct FMaxDiff
		{
			double Value = -1.0;
			int32 ServerFrame = INDEX_NONE;
		};
		TMap<FString, FMaxDiff> MaxDiffByPath;
		TArray<TSharedPtr<FJsonValue>> InlineRows;
		int32 AlignedFrameCount = 0;
		int32 FramesOverTolerance = 0;

		for (const TPair<int32, TMap<FString, TSharedPtr<FJsonValue>>>& FrameA : SideA.ValuesByServerFrame)
		{
			const TMap<FString, TSharedPtr<FJsonValue>>* ValuesB = SideB.ValuesByServerFrame.Find(FrameA.Key);
			if (!ValuesB)
			{
				continue;
			}

			++AlignedFrameCount;
			bool bOverTolerance = false;
			const TSharedRef<FJsonObject> Diff = MakeShared<FJsonObject>();

			for (const FString& Path : Paths)
			{
				// Frame paths are context: they differ between recordings on every frame.
				if (IsFramePath(Path))
				{
					continue;
				}

				const TSharedPtr<FJsonValue> ValueA = FrameA.Value.FindRef(Path);
				const TSharedPtr<FJsonValue> ValueB = ValuesB->FindRef(Path);
				bOverTolerance |= ValuesDiffer(ValueA, ValueB, Tolerance);

				if (GetValueType(ValueA) == EPathValueType::Number && GetValueType(ValueB) == EPathValueType::Number)
				{
					const double Difference = ValueB->AsNumber() - ValueA->AsNumber();
					Diff->SetNumberField(Path, Difference);

					FMaxDiff& Max = MaxDiffByPath.FindOrAdd(Path);
					if (FMath::Abs(Difference) > Max.Value)
					{
						Max.Value = FMath::Abs(Difference);
						Max.ServerFrame = FrameA.Key;
					}
				}
			}

			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("ServerFrame"), FrameA.Key);
			Row->SetObjectField(TEXT("A"), ValuesJson(FrameA.Value));
			Row->SetObjectField(TEXT("B"), ValuesJson(*ValuesB));
			Row->SetObjectField(TEXT("Diff"), Diff);

			const TSharedRef<FJsonValueObject> RowValue = MakeShared<FJsonValueObject>(Row);
			OutAllRows.Add(RowValue);
			if (bOverTolerance)
			{
				++FramesOverTolerance;
				if (MaxRows <= 0 || InlineRows.Num() < MaxRows)
				{
					InlineRows.Add(RowValue);
				}
			}
		}

		const TSharedRef<FJsonObject> MaxDiffJson = MakeShared<FJsonObject>();
		for (const TPair<FString, FMaxDiff>& Max : MaxDiffByPath)
		{
			const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetNumberField(TEXT("Value"), Max.Value.Value);
			Entry->SetNumberField(TEXT("ServerFrame"), Max.Value.ServerFrame);
			MaxDiffJson->SetObjectField(Max.Key, Entry);
		}

		const TSharedRef<FJsonObject> Unaligned = MakeShared<FJsonObject>();
		Unaligned->SetNumberField(TEXT("A"), SideA.UnalignedFrames);
		Unaligned->SetNumberField(TEXT("B"), SideB.UnalignedFrames);

		TArray<TSharedPtr<FJsonValue>> ResimJson;
		for (const int32 ServerFrame : SideB.ResimServerFrames)
		{
			ResimJson.Add(MakeShared<FJsonValueNumber>(ServerFrame));
		}

		Result->SetBoolField(TEXT("bComplete"), bComplete);
		Result->SetNumberField(TEXT("AlignedFrameCount"), AlignedFrameCount);
		Result->SetNumberField(TEXT("FramesOverTolerance"), FramesOverTolerance);
		Result->SetObjectField(TEXT("MaxDiff"), MaxDiffJson);
		Result->SetObjectField(TEXT("UnalignedFrames"), Unaligned);
		Result->SetArrayField(TEXT("ResimServerFramesB"), ResimJson);
		Result->SetArrayField(TEXT("Rows"), InlineRows);

		TSet<FString> ResolvedOnEitherSide = SideA.Resolved;
		ResolvedOnEitherSide.Append(SideB.Resolved);
		Result->SetArrayField(TEXT("UnknownPaths"), MakeUnknownPathsJson(Paths, ResolvedOnEitherSide, SideA.LastFrame.IsSet() ? SideA.LastFrame : SideB.LastFrame));

		const TSharedRef<FJsonObject> UndecodedJson = MakeShared<FJsonObject>();
		UndecodedJson->SetArrayField(TEXT("A"), UndecodedToJson(SideA.Undecoded));
		UndecodedJson->SetArrayField(TEXT("B"), UndecodedToJson(SideB.Undecoded));
		Result->SetObjectField(TEXT("Undecoded"), UndecodedJson);
		return Result;
	}

	TArray<TSharedPtr<FJsonValue>> UndecodedToJson(const TArray<FUndecodedEntry>& Undecoded)
	{
		TArray<TSharedPtr<FJsonValue>> Result;
		for (const FUndecodedEntry& Entry : Undecoded)
		{
			const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("Source"), Entry.Source);
			Json->SetStringField(TEXT("TypePath"), Entry.TypePath);
			Json->SetStringField(TEXT("Reason"), Entry.Reason);
			Result.Add(MakeShared<FJsonValueObject>(Json));
		}
		return Result;
	}

	TSharedRef<FJsonObject> DescribeData(FChaosVDRecording& Recording, const FWalkRequest& Request, bool bComplete, int32 ValuesAtFrame, const FString& SourceFilter)
	{
		using namespace QueryPrivate;

		struct FPathStats
		{
			EPathValueType Type = EPathValueType::Null;
			int32 FramesPresent = 0;
			int32 MaxElements = 0;
		};

		const TArray<FString> Filters = SplitFilter(SourceFilter);
		TMap<FString, FPathStats> StatsByPath;
		TSharedPtr<FJsonObject> Values;
		bool bValuesTruncated = false;
		int32 FirstFrame = INDEX_NONE;
		int32 LastFrame = INDEX_NONE;
		TArray<FUndecodedEntry> Undecoded;

		const bool bSolverFound = WalkFrames(Recording, Request,
			[ValuesAtFrame, &Filters, &StatsByPath, &Values, &bValuesTruncated, &FirstFrame, &LastFrame](const FSourceFrame& Frame)
		{
			FirstFrame = FirstFrame == INDEX_NONE ? Frame.SolverFrame : FirstFrame;
			LastFrame = Frame.SolverFrame;
			const bool bCaptureValues = Frame.SolverFrame == ValuesAtFrame;
			if (bCaptureValues)
			{
				Values = MakeShared<FJsonObject>();
			}

			TSet<FString> CountedThisFrame;
			for (const TPair<FString, TSharedRef<FJsonObject>>& Source : Frame.Sources)
			{
				if (!SourceWanted(Filters, Source.Key))
				{
					continue;
				}

				TArray<FPathLeaf> Leaves;
				FlattenPaths(Source.Key, Source.Value, Leaves);
				for (const FPathLeaf& Leaf : Leaves)
				{
					// Array elements are described once, as [*], so long arrays do not flood the result.
					const FString CollapsedPath = CollapseArrayIndices(Leaf.Path);
					FPathStats& Stats = StatsByPath.FindOrAdd(CollapsedPath);
					Stats.Type = Leaf.Type;
					if (Leaf.Type == EPathValueType::Array)
					{
						const FString RelativeArrayPath = Leaf.Path.RightChop(Source.Key.Len() + 1);
						const TSharedPtr<FJsonValue> ArrayValue = FindPathValue(Source.Value, RelativeArrayPath);
						Stats.MaxElements = FMath::Max(Stats.MaxElements, ArrayValue.IsValid() ? ArrayValue->AsArray().Num() : 0);
					}
					bool bAlreadyCounted = false;
					CountedThisFrame.Add(CollapsedPath, &bAlreadyCounted);
					if (!bAlreadyCounted)
					{
						++Stats.FramesPresent;
					}

					if (bCaptureValues && Leaf.Type != EPathValueType::Object && Leaf.Type != EPathValueType::Array)
					{
						if (HasArrayIndexAtLeast(Leaf.Path, MaxValuesPerArray))
						{
							bValuesTruncated = true;
							continue;
						}
						const FString RelativePath = Leaf.Path.RightChop(Source.Key.Len() + 1);
						if (const TSharedPtr<FJsonValue> Value = FindPathValue(Source.Value, RelativePath))
						{
							Values->SetField(Leaf.Path, Value);
						}
					}
				}
			}
		}, Undecoded);

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		if (!bSolverFound)
		{
			Result->SetStringField(TEXT("Error"), FString::Printf(TEXT("Solver %d is not in the recording."), Request.SolverId));
			return Result;
		}

		StatsByPath.KeySort(TLess<FString>());

		TArray<TSharedPtr<FJsonValue>> PathsJson;
		for (const TPair<FString, FPathStats>& PathAndStats : StatsByPath)
		{
			const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("Path"), PathAndStats.Key);
			Entry->SetStringField(TEXT("Type"), GetValueTypeName(PathAndStats.Value.Type));
			Entry->SetNumberField(TEXT("FramesPresent"), PathAndStats.Value.FramesPresent);
			if (PathAndStats.Value.Type == EPathValueType::Array)
			{
				Entry->SetNumberField(TEXT("MaxElements"), PathAndStats.Value.MaxElements);
			}
			PathsJson.Add(MakeShared<FJsonValueObject>(Entry));
		}

		Result->SetBoolField(TEXT("bComplete"), bComplete);
		Result->SetField(TEXT("FrameRange"), RangeJson(FirstFrame, LastFrame));
		Result->SetArrayField(TEXT("Paths"), PathsJson);
		Result->SetArrayField(TEXT("Undecoded"), UndecodedToJson(Undecoded));
		if (Values.IsValid())
		{
			Result->SetObjectField(TEXT("ValuesAtFrame"), Values);
			Result->SetBoolField(TEXT("bValuesTruncated"), bValuesTruncated);
		}
		return Result;
	}
}
