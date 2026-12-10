// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Navigation/ChaosVDEventSearch.h"

#include "ChaosVDRecording.h"
#include "DataWrappers/ChaosVDCharacterGroundConstraintDataWrappers.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Paths.h"
#include "Series/ChaosVDSeriesPaths.h"
#include "Series/ChaosVDSeriesQueries.h"
#include "TraceSessionsManager.h"

namespace UE::ChaosVDToolset::Navigation
{
	namespace Private
	{
		/** Reads true, false, 1, 0, on, off, yes and no, ignoring case and surrounding spaces. */
		bool ParseBoolText(const FString& InText, bool& bOutValue)
		{
			const FString Text = InText.TrimStartAndEnd();
			for (const TCHAR* TrueText : { TEXT("true"), TEXT("1"), TEXT("on"), TEXT("yes") })
			{
				if (Text.Equals(TrueText, ESearchCase::IgnoreCase))
				{
					bOutValue = true;
					return true;
				}
			}
			for (const TCHAR* FalseText : { TEXT("false"), TEXT("0"), TEXT("off"), TEXT("no") })
			{
				if (Text.Equals(FalseText, ESearchCase::IgnoreCase))
				{
					bOutValue = false;
					return true;
				}
			}
			return false;
		}

		/** Whether a value matches the text a caller passed: empty matches anything, numbers compare numerically, and text
		 * that is not a bool matches no bool. */
		bool ValueMatches(const TSharedPtr<FJsonValue>& Value, const FString& Text)
		{
			if (Text.IsEmpty())
			{
				return true;
			}

			switch (Series::GetValueType(Value))
			{
			case Series::EPathValueType::String:
				return Value->AsString().Equals(Text, ESearchCase::IgnoreCase);
			case Series::EPathValueType::Number:
				return Text.IsNumeric() && FMath::IsNearlyEqual(Value->AsNumber(), FCString::Atod(*Text));
			case Series::EPathValueType::Bool:
			{
				bool bTextValue = false;
				return ParseBoolText(Text, bTextValue) && Value->AsBool() == bTextValue;
			}
			default:
				return false;
			}
		}

		bool IsEvent(const FEventQuery& Query, const TSharedPtr<FJsonValue>& Before, const TSharedPtr<FJsonValue>& After)
		{
			switch (Query.Kind)
			{
			case EEventKind::Changes:
				return Series::ValuesDiffer(Before, After, 0.0) && ValueMatches(Before, Query.FromValue) && ValueMatches(After, Query.ToValue);
			case EEventKind::CrossesAbove:
				return Series::GetValueType(Before) == Series::EPathValueType::Number && Series::GetValueType(After) == Series::EPathValueType::Number
					&& Before->AsNumber() <= Query.Threshold && After->AsNumber() > Query.Threshold;
			case EEventKind::CrossesBelow:
				return Series::GetValueType(Before) == Series::EPathValueType::Number && Series::GetValueType(After) == Series::EPathValueType::Number
					&& Before->AsNumber() >= Query.Threshold && After->AsNumber() < Query.Threshold;
			default:
				return false;
			}
		}
	}

	TSharedRef<FJsonObject> FindEvents(FChaosVDRecording& Recording, const Series::FWalkRequest& Request, const FEventQuery& Query, bool bComplete)
	{
		Series::FWalkRequest NarrowedRequest = Request;
		if (NarrowedRequest.WantedSources.IsEmpty() && !Query.Path.StartsWith(TEXT("Frame.")))
		{
			NarrowedRequest.WantedSources.Add(Query.Path);
		}

		TSharedPtr<FJsonValue> Previous;
		bool bEverResolved = false;
		int32 EventCount = 0;
		TArray<TSharedPtr<FJsonValue>> Events;
		TArray<Series::FUndecodedEntry> Undecoded;

		const bool bSolverFound = Series::WalkFrames(Recording, NarrowedRequest, [&Query, &Previous, &bEverResolved, &EventCount, &Events](const Series::FSourceFrame& Frame)
		{
			if (Frame.bResim && !Query.bIncludeResim)
			{
				return;
			}

			const TSharedPtr<FJsonValue> Current = Series::ResolvePathInFrame(Frame, Query.Path);
			if (!Current.IsValid())
			{
				return;
			}
			bEverResolved = true;

			if (Previous.IsValid() && Private::IsEvent(Query, Previous, Current))
			{
				++EventCount;
				if (Query.MaxEvents <= 0 || Events.Num() < Query.MaxEvents)
				{
					const TSharedRef<FJsonObject> Event = MakeShared<FJsonObject>();
					Event->SetNumberField(TEXT("SolverFrame"), Frame.SolverFrame);
					Event->SetNumberField(TEXT("ServerFrame"), Frame.ServerFrame);
					Event->SetBoolField(TEXT("bResim"), Frame.bResim);
					Event->SetField(TEXT("Before"), Previous);
					Event->SetField(TEXT("After"), Current);
					Events.Add(MakeShared<FJsonValueObject>(Event));
				}
			}
			Previous = Current;
		}, Undecoded);

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		if (!bSolverFound)
		{
			Result->SetStringField(TEXT("Error"), FString::Printf(TEXT("Solver %d is not in the recording."), Request.SolverId));
			return Result;
		}
		if (!bEverResolved)
		{
			Result->SetStringField(TEXT("Error"), FString::Printf(TEXT("Path '%s' never resolves in the range; call CvdDescribeData to list the paths that exist."), *Query.Path));
			return Result;
		}

		Result->SetBoolField(TEXT("bComplete"), bComplete);
		Result->SetStringField(TEXT("Path"), Query.Path);
		Result->SetNumberField(TEXT("EventCount"), EventCount);
		Result->SetBoolField(TEXT("bTruncated"), Events.Num() < EventCount);
		Result->SetArrayField(TEXT("Events"), Events);
		Result->SetArrayField(TEXT("Undecoded"), Series::UndecodedToJson(Undecoded));
		return Result;
	}

	TSharedPtr<FChaosVDCharacterGroundConstraint> FindCharacterGroundConstraint(const FChaosVDSolverFrameData& FrameData, int32 CharacterParticleIndex)
	{
		// Each substep records the constraints again; the last one is the end of frame state.
		for (int32 Index = FrameData.RecordedCharacterGroundConstraints.Num() - 1; Index >= 0; --Index)
		{
			const TSharedPtr<FChaosVDCharacterGroundConstraint>& Constraint = FrameData.RecordedCharacterGroundConstraints[Index];
			if (Constraint.IsValid() && Constraint->CharacterParticleIndex == CharacterParticleIndex)
			{
				return Constraint;
			}
		}
		return nullptr;
	}

	FVector ComputeFramingLocation(const FBox& Bounds, const FVector& ViewDirection, double FovDegrees)
	{
		constexpr double Margin = 1.15;
		const FVector Direction = ViewDirection.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		const double Radius = FMath::Max(Bounds.GetExtent().Size(), 1.0);
		const double HalfFov = FMath::DegreesToRadians(FMath::Clamp(FovDegrees, 10.0, 170.0) * 0.5);
		return Bounds.GetCenter() - Direction * (Radius * Margin / FMath::Sin(HalfFov));
	}

	bool SessionsShowFile(TConstArrayView<UE::TraceBasedDebuggers::FTraceSessionDescriptor> Sessions, const FString& FilePath)
	{
		// CVD names the session of a loaded file after the file path.
		return Sessions.Num() == 1 && !Sessions[0].bIsLiveSession && FPaths::IsSamePath(Sessions[0].SessionName, FilePath);
	}

	bool IsViewerReadyForFrame(int32 SolverTrackMaxFrames, int32 Frame, int32 GameTrackMaxFrames)
	{
		return Frame < SolverTrackMaxFrames && GameTrackMaxFrames > 0;
	}

	bool RecordingCannotShowInViewer(int32 RecordingGameFrames, bool bAnalysisComplete)
	{
		return bAnalysisComplete && RecordingGameFrames <= 0;
	}
}
