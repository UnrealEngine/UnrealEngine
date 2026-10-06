// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorPerformanceAsyncResult.h"

#include "MetaHumanAnimatorPerformanceInternal.h"
#include "MetaHumanPerformance.h"
#include "Utils/MetaHumanPerformanceNotifier.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanAnimatorPerformanceAsyncResult)

#define LOCTEXT_NAMESPACE "MetaHumanAnimatorPerformanceResult"

namespace MetaHumanAnimatorToolsetPrivate
{

static EPerformanceStageLabel ResolveStageLabel(const UMetaHumanPerformance* Performance, int32 BroadcastStageIndex)
{
    if (!IsValid(Performance))
    {
        return EPerformanceStageLabel::Unknown;
    }

    if (Performance->InputType == EDataInputType::Audio)
    {
        return EPerformanceStageLabel::AudioSolve;
    }

    if (Performance->InputType == EDataInputType::MonoFootage)
    {
        if (BroadcastStageIndex == 1)
        {
            return Performance->bFaceTracking
                ? EPerformanceStageLabel::FaceSolve
                : EPerformanceStageLabel::Unknown;
        }

        if (BroadcastStageIndex > 1)
        {
            if (Performance->bBodyTracking)
            {
                return EPerformanceStageLabel::BodySolve;
            }

            return Performance->bFaceTracking
                ? EPerformanceStageLabel::FaceSolve
                : EPerformanceStageLabel::Unknown;
        }

        return EPerformanceStageLabel::Unknown;
    }

    if (Performance->SolveType == ESolveType::Preview)
    {
        if (BroadcastStageIndex == 2)
        {
            return EPerformanceStageLabel::FaceSolve;
        }

        if (BroadcastStageIndex == 3)
        {
            return EPerformanceStageLabel::AnimationFiltering;
        }
    }
    else
    {
        if (BroadcastStageIndex == 1)
        {
            return EPerformanceStageLabel::FaceSolve;
        }

        if (BroadcastStageIndex == 2)
        {
            return EPerformanceStageLabel::MeshPostProcessing;
        }

        if (BroadcastStageIndex == 3)
        {
            return EPerformanceStageLabel::AnimationFiltering;
        }
    }

    // UMetaHumanPerformance::ProcessComplete (MetaHumanPerformance.cpp) sets PipelineStage to this same sentinel
    // to mean "skip all subsequent stages"; it carries no other meaning here.
    constexpr int32 FinalStageSentinel = 999;
    if (BroadcastStageIndex >= FinalStageSentinel)
    {
        if (Performance->SolveType == ESolveType::Preview && Performance->bSkipFiltering)
        {
            return EPerformanceStageLabel::FaceSolve;
        }

        return Performance->bSkipFiltering
            ? EPerformanceStageLabel::MeshPostProcessing
            : EPerformanceStageLabel::AnimationFiltering;
    }

    return EPerformanceStageLabel::Unknown;
}

/**
 * Classify a terminal pipeline exit status. Everything that is not Ok is a failure: the graph-construction
 * statuses and StartError mean the pipeline never ran, ProcessError and EndError mean it ran and failed, Aborted means
 * it was cancelled rather than failing, and the remainder are reported honestly as unknown rather than being
 * folded into a plausible-looking bucket.
 */
static EPerformanceErrorCode ClassifyPipelineExitStatus(UE::MetaHuman::Pipeline::EPipelineExitStatus InExitStatus)
{
    using EExitStatus = UE::MetaHuman::Pipeline::EPipelineExitStatus;

    switch (InExitStatus)
    {
        case EExitStatus::Ok:
            return EPerformanceErrorCode::None;

        // The graph was rejected before any frame was processed, so nothing started.
        case EExitStatus::OutOfScope:
        case EExitStatus::AlreadyRunning:
        case EExitStatus::NotInGameThread:
        case EExitStatus::InvalidNodeTypeName:
        case EExitStatus::InvalidNodeName:
        case EExitStatus::DuplicateNodeName:
        case EExitStatus::InvalidPinName:
        case EExitStatus::DuplicatePinName:
        case EExitStatus::InvalidConnection:
        case EExitStatus::AmbiguousConnection:
        case EExitStatus::Unconnected:
        case EExitStatus::LoopConnection:
        case EExitStatus::StartError:
        case EExitStatus::InsufficientThreadsForNodes:
            return EPerformanceErrorCode::PipelineStartFailed;

        // Cancellation, not failure: FPipelineProcess reports this from the same site that otherwise reports Ok
        // (IsAborted() ? Aborted : Ok), and UMetaHumanPerformance::CancelPipeline is the caller-visible route to it.
        // Kept separate from the error statuses below so the retry advice can differ.
        case EExitStatus::Aborted:
            return EPerformanceErrorCode::PipelineAborted;

        //~ TooFast's meaning is not established anywhere in MetaHumanPerformance, so it stays grouped with the
        //~ genuine processing errors rather than being reclassified on a guess.
        // The pipeline ran and then failed part way through.
        case EExitStatus::ProcessError:
        case EExitStatus::EndError:
        case EExitStatus::TooFast:
            return EPerformanceErrorCode::PipelineFailed;

        case EExitStatus::Unknown:
        default:
            return EPerformanceErrorCode::UnknownPipelineError;
    }
}

/** Stable bracket label for a classified code, taken from the enum itself so the text can never drift from the code. */
static FString GetPerformanceErrorCodeName(EPerformanceErrorCode InErrorCode)
{
    if (const UEnum* ErrorEnum = StaticEnum<EPerformanceErrorCode>())
    {
        return ErrorEnum->GetNameStringByValue(static_cast<int64>(InErrorCode));
    }

    return FString::FromInt(static_cast<int32>(InErrorCode));
}

/** Whether the solve was configured to produce face animation (either from video footage tracking or audio-to-animation solve). */
static bool IsFaceProcessingExpected(const UMetaHumanPerformance* InPerformance)
{
    return IsValid(InPerformance)
        && (InPerformance->InputType == EDataInputType::DepthFootage
            || InPerformance->InputType == EDataInputType::Audio
            || (InPerformance->InputType == EDataInputType::MonoFootage && InPerformance->bFaceTracking));
}

static void GetNumberOfFramesWithFaceAnimationAndSummary(
    UMetaHumanPerformance* InPerformance,
    int32& OutNumberOfFrames,
    int64& OutNumConsideredFrames,
    FString& OutDiagnostics)
{
    OutNumberOfFrames = 0;
    OutNumConsideredFrames = 0;
    OutDiagnostics.Reset();

    if (!IsValid(InPerformance))
    {
        return;
    }

    constexpr float MissingFaceFractionThreshold = 0.5f;

    const int64 StartFrame = static_cast<int64>(InPerformance->StartFrameToProcess);
    const int64 EndFrame = static_cast<int64>(InPerformance->EndFrameToProcess);

    if (IsFaceProcessingExpected(InPerformance) && EndFrame > StartFrame)
    {
        int64 FramesWithoutFace = 0;

        const TRange<FFrameNumber>& ProcessingLimitFrameRange = InPerformance->GetProcessingLimitFrameRange();
        if (!ProcessingLimitFrameRange.HasLowerBound() || !ProcessingLimitFrameRange.HasUpperBound())
        {
            return;
        }

        const int64 ProcessingLimitStartFrame = static_cast<int64>(ProcessingLimitFrameRange.GetLowerBoundValue().Value);
        const int64 FirstAnimationDataIndex = StartFrame - ProcessingLimitStartFrame;
        const int64 NumRequestedFrames = EndFrame - StartFrame;

        for (int64 FrameIndex = 0; FrameIndex < NumRequestedFrames; ++FrameIndex)
        {
            const int32 FrameNumber = static_cast<int32>(StartFrame + FrameIndex);
            if (InPerformance->GetExcludedFrame(FrameNumber) != EFrameRangeType::None)
            {
                continue;
            }

            ++OutNumConsideredFrames;

            const int64 AnimationDataIndex = FirstAnimationDataIndex + FrameIndex;
            const bool bHasDataInArray = (AnimationDataIndex >= 0 && AnimationDataIndex < InPerformance->AnimationData.Num());
            if (bHasDataInArray && FrameHasFacialControls(InPerformance->AnimationData[AnimationDataIndex].AnimationData))
            {
                ++OutNumberOfFrames;
            }
            else
            {
                ++FramesWithoutFace;
            }
        }

        const float MissingFraction = OutNumConsideredFrames > 0
            ? static_cast<float>(FramesWithoutFace) / static_cast<float>(OutNumConsideredFrames)
            : 0.0f;
        if (MissingFraction > MissingFaceFractionThreshold)
        {
            if (InPerformance->InputType == EDataInputType::Audio)
            {
                OutDiagnostics = FString::Printf(TEXT("No facial animation curves were generated in %lld of %lld eligible processed frames (excluding user-defined exclusions) (%.1f %%) in range [%d, %d]."),
                    FramesWithoutFace,
                    OutNumConsideredFrames,
                    MissingFraction * 100.0f,
                    InPerformance->StartFrameToProcess,
                    InPerformance->EndFrameToProcess);
            }
            else
            {
                OutDiagnostics = FString::Printf(TEXT("No face was detected in %lld of %lld eligible processed frames (excluding user-defined exclusions) (%.1f %%) in range [%d, %d]. See https://dev.epicgames.com/documentation/metahuman/facial-performance-capture-guidelines for guidance on capture and processing."),
                    FramesWithoutFace,
                    OutNumConsideredFrames,
                    MissingFraction * 100.0f,
                    InPerformance->StartFrameToProcess,
                    InPerformance->EndFrameToProcess);
            }
        }
    }
}

static void GetNumberOfFramesWithBodyAnimationAndSummary(
    UMetaHumanPerformance* InPerformance,
    int32& OutNumberOfFrames,
    int64& OutNumConsideredFrames,
    FString& OutDiagnostics)
{
    OutNumberOfFrames = 0;
    OutNumConsideredFrames = 0;
    OutDiagnostics.Reset();

    if (!IsValid(InPerformance))
    {
        return;
    }

    const int64 StartFrame = static_cast<int64>(InPerformance->StartFrameToProcess);
    const int64 EndFrame = static_cast<int64>(InPerformance->EndFrameToProcess);
    const int64 NumRequestedFrames = EndFrame - StartFrame;
    if (NumRequestedFrames <= 0)
    {
        return;
    }

    const TRange<FFrameNumber>& ProcessingLimitFrameRange = InPerformance->GetProcessingLimitFrameRange();
    if (!ProcessingLimitFrameRange.HasLowerBound() || !ProcessingLimitFrameRange.HasUpperBound())
    {
        return;
    }

    const int64 ProcessingLimitStartFrame = static_cast<int64>(ProcessingLimitFrameRange.GetLowerBoundValue().Value);
    const int64 FirstAnimationDataIndex = StartFrame - ProcessingLimitStartFrame;

    for (int64 FrameIndex = 0; FrameIndex < NumRequestedFrames; ++FrameIndex)
    {
        const int32 FrameNumber = static_cast<int32>(StartFrame + FrameIndex);
        if (InPerformance->GetExcludedFrame(FrameNumber) != EFrameRangeType::None)
        {
            continue;
        }

        ++OutNumConsideredFrames;

        const int64 AnimationDataIndex = FirstAnimationDataIndex + FrameIndex;
        const bool bHasDataInArray = (AnimationDataIndex >= 0 && AnimationDataIndex < InPerformance->AnimationData.Num());
        if (bHasDataInArray && !InPerformance->AnimationData[AnimationDataIndex].BodyAnimationData.IsEmpty())
        {
            ++OutNumberOfFrames;
        }
    }

    const int64 FramesWithoutBodyAnimation = OutNumConsideredFrames - OutNumberOfFrames;
    const float InvalidFraction = OutNumConsideredFrames > 0
        ? static_cast<float>(FramesWithoutBodyAnimation) / static_cast<float>(OutNumConsideredFrames)
        : 0.0f;
    static constexpr float InvalidFractionThreshold = 0.5f;
    if (InvalidFraction > InvalidFractionThreshold)
    {
        OutDiagnostics = FString::Printf(
            TEXT("Body animation was invalid in %lld of %lld eligible processed frames (%.1f %%) in range [%d, %d]."),
            FramesWithoutBodyAnimation,
            OutNumConsideredFrames,
            InvalidFraction * 100.0f,
            InPerformance->StartFrameToProcess,
            InPerformance->EndFrameToProcess);
    }
}

}

void UMetaHumanPerformanceGenerationAsyncResult::AttachNotifier(TSharedRef<FMetaHumanPerformanceNotifier> InNotifier)
{
    Notifier = InNotifier;
}

void UMetaHumanPerformanceGenerationAsyncResult::ResetNotifier()
{
	Notifier.Reset();
}

void UMetaHumanPerformanceGenerationAsyncResult::StartNotifier()
{
    if (Notifier.IsValid())
    {
		Notifier->StartShowing();
		Notifier->AttachButton(LOCTEXT("PerformanceCancel", "Cancel Process"), FSimpleDelegate::CreateUObject(this, &UMetaHumanPerformanceGenerationAsyncResult::CancelPerformance));
    }
}

void UMetaHumanPerformanceGenerationAsyncResult::SetStartTimeSeconds(double InStartTimeSeconds)
{
    StartTimeSeconds = InStartTimeSeconds;
    StageStartTimeSeconds = InStartTimeSeconds;
}

void UMetaHumanPerformanceGenerationAsyncResult::SetStageStartTimeSeconds(double InStageStartTimeSeconds)
{
    StageStartTimeSeconds = InStageStartTimeSeconds;
}

void UMetaHumanPerformanceGenerationAsyncResult::AttachPerformance(UMetaHumanPerformance* InPerformance)
{
    Performance = InPerformance;
    if (IsValid(InPerformance))
    {
        InPerformance->AddToRoot();
    }
}

void UMetaHumanPerformanceGenerationAsyncResult::HandleStageFinished(int32 InStage)
{
    FMetaHumanPerformanceStageReport& Report = Value.StageReports.AddDefaulted_GetRef();
    Report.StageLabel = MetaHumanAnimatorToolsetPrivate::ResolveStageLabel(Performance, InStage);
    if (IsValid(Performance))
    {
        const TArray<FFrameRange> PipelineRanges = Performance->GetPipelineFrameRangesArray();
        const int32 RangeIndex = Performance->GetPipelineFrameRange();
        if (PipelineRanges.IsValidIndex(RangeIndex))
        {
            Report.FrameRange = PipelineRanges[RangeIndex];
        }
    }
    //~ The stage delegate carries only a stage index, so completion is all this callback can observe.
    //~ HandleProcessingFinished clears this flag on the trailing report if the operation failed here.
    Report.bCompleted = true;
    Report.DurationSeconds = FPlatformTime::Seconds() - StageStartTimeSeconds;
    StageStartTimeSeconds = FPlatformTime::Seconds();
}

void UMetaHumanPerformanceGenerationAsyncResult::HandleProcessingFinished(TSharedPtr<const UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
    // The pipeline broadcasts this delegate for both success and failure, so the exit status is the
    // only thing that distinguishes them. Treating the callback itself as success reports every
    // pipeline failure to the caller as a completed solve.
    const UE::MetaHuman::Pipeline::EPipelineExitStatus ExitStatus = InPipelineData.IsValid()
        ? InPipelineData->GetExitStatus()
        : UE::MetaHuman::Pipeline::EPipelineExitStatus::Unknown;

    const EPerformanceErrorCode ClassifiedCode = MetaHumanAnimatorToolsetPrivate::ClassifyPipelineExitStatus(ExitStatus);
    const bool bPipelineSucceeded = ClassifiedCode == EPerformanceErrorCode::None;

    FMetaHumanPerformanceGenerationResult CompletedValue = Value;
    CompletedValue.bSucceeded = bPipelineSucceeded;
    CompletedValue.ErrorCode = ClassifiedCode;

    if (!bPipelineSucceeded)
    {
        // The pipeline stops at its first failure, so the stage still open when it stopped is the one that failed.
        if (CompletedValue.StageReports.Num() > 0)
        {
            CompletedValue.StageReports.Last().bCompleted = false;
        }

        const FString NodeName = InPipelineData.IsValid() && !InPipelineData->GetErrorNodeName().IsEmpty()
            ? InPipelineData->GetErrorNodeName()
            : TEXT("Unknown");
        const FString NodeMessage = InPipelineData.IsValid() && !InPipelineData->GetErrorMessage().IsEmpty()
            ? InPipelineData->GetErrorMessage()
            : TEXT("Unknown");
        const int32 NodeCode = InPipelineData.IsValid() ? InPipelineData->GetErrorNodeCode() : 0;

        const UEnum* StageEnum = StaticEnum<EPerformanceStageLabel>();
        const FString StageName = (CompletedValue.StageReports.Num() > 0 && StageEnum != nullptr)
            ? StageEnum->GetNameStringByValue(static_cast<int64>(CompletedValue.StageReports.Last().StageLabel))
            : TEXT("Unknown");

        CompletedValue.ErrorMessage = FString::Printf(
            TEXT("[%s] Stage=%s; Node=%s; Code=%d; Message=%s"),
            *MetaHumanAnimatorToolsetPrivate::GetPerformanceErrorCodeName(ClassifiedCode),
            *StageName,
            *NodeName,
            NodeCode,
            *NodeMessage);

        if (ClassifiedCode == EPerformanceErrorCode::PipelineStartFailed)
        {
            CompletedValue.NextAction = TEXT("The pipeline was rejected before processing began, so no frames were solved. Report the node and code to the user; retrying with the same inputs fails identically.");
        }
        else if (ClassifiedCode == EPerformanceErrorCode::PipelineAborted)
        {
			CompletedValue.NextAction = TEXT("Processing was canceled by the user before it finished. Nothing is wrong with the inputs. Any Performance asset named in this result was created and is preserved, but its animation is incomplete. Tell the user it was canceled. Do not retry or re-invoke this tool unless the user explicitly asks to run it again.");
        }
        else
        {
            CompletedValue.NextAction = TEXT("Report the stage, node, and code to the user. Any Performance asset named in this result was created and is preserved, but its animation is incomplete; retrying with the same inputs fails identically.");
        }
    }

    CompletedValue.AnimationDataStatus = !bPipelineSucceeded
        ? EAnimationDataStatus::Failed
        : (IsValid(Performance) && Performance->ContainsAnimationDataType(EFrameAnimationDataType::Any) ? EAnimationDataStatus::Produced : EAnimationDataStatus::NoValidAnimationData);
    CompletedValue.TotalDurationSeconds = FPlatformTime::Seconds() - StartTimeSeconds;

    // A pipeline that failed during setup can finish without a surviving Performance, so every read
    // below is guarded rather than assuming the success-path invariant holds.
    if (!IsValid(Performance))
    {
        Complete(MoveTemp(CompletedValue));
        return;
    }

    CompletedValue.PerformanceAssetPath = FSoftObjectPath(Performance.Get());
    CompletedValue.ResolvedInputType = Performance->InputType;

    // Diagnostics describe the quality of a completed solve, so they are only gathered for one. On a failed or
    // cancelled run the frame counts would be partial, and the depth reducer counts any frame whose diagnostics
    // were never populated as a bad frame (its NumFacePixels reads 0), producing a footage-quality warning that
    // blames the capture for what was actually a pipeline failure. Leaving the optional unset omits the field
    // outright rather than reporting a default-constructed one that reads as a real all-zero measurement.
    if (!bPipelineSucceeded)
    {
        Complete(MoveTemp(CompletedValue));
        return;
    }

    FMetaHumanPerformanceDiagnostics& Diagnostics = CompletedValue.Diagnostics.Emplace();

    TArray<FString> DiagnosticsIssue;

    int64 NumEligibleFaceFrames = 0;
    FString& FaceAnimationSummary = DiagnosticsIssue.AddDefaulted_GetRef();
    MetaHumanAnimatorToolsetPrivate::GetNumberOfFramesWithFaceAnimationAndSummary(
        Performance,
        Diagnostics.FramesWithAnimationData,
        NumEligibleFaceFrames,
        FaceAnimationSummary);

    if (Performance->InputType == EDataInputType::MonoFootage && Performance->bBodyTracking && MetaHumanAnimatorToolsetPrivate::IsBodySolveAvailable())
    {
        int64 NumEligibleBodyFrames = 0;
        FString& BodyAnimationSummary = DiagnosticsIssue.AddDefaulted_GetRef();
        MetaHumanAnimatorToolsetPrivate::GetNumberOfFramesWithBodyAnimationAndSummary(
            Performance,
            Diagnostics.FramesWithBodyAnimationData,
            NumEligibleBodyFrames,
            BodyAnimationSummary);
    }

    if (Performance->InputType == EDataInputType::DepthFootage && !Performance->bSkipDiagnostics && MetaHumanAnimatorToolsetPrivate::IsDepthSolveAvailable())
    {
        FText DepthAnimationSummary;

        // UMetaHumanPerformance owns the depth thresholds (face coverage, face width, scale-vs-Identity)
        // and reduces its per-frame DepthMapDiagnosticResults against them, so the reduced verdict and its
        // remedy text are reported here rather than the raw per-frame array.
        Diagnostics.bDepthDiagnosticsIndicateIssue = Performance->DiagnosticsIndicatesProcessingIssue(DepthAnimationSummary);
        if (!DepthAnimationSummary.IsEmptyOrWhitespace())
        {
            DiagnosticsIssue.Add(DepthAnimationSummary.ToString());
        }
    }

    // Each contributor above reserves its slot up front but may leave it empty when it has nothing to
    // report. Joining those empty slots would emit bare separator newlines and make Summary non-empty
    // for a clean solve, breaking the documented "empty means no warning was produced" contract.
    DiagnosticsIssue.RemoveAll([](const FString& Issue)
    {
        return Issue.TrimStartAndEnd().IsEmpty();
    });

    Diagnostics.Summary = FString::Join(DiagnosticsIssue, TEXT("\n"));

    // ContainsAnimationDataType(Any) above is satisfied by a single solved frame, so a solve that found a face on a
    // handful of frames is otherwise reported identically to a fully clean one. Where the face diagnostics ran they
    // hold the real per-frame count, so use it to separate a complete solve from a partial one. Only ever refines
    // Produced downward to PartiallyProduced here - NoValidAnimationData above already covers the "nothing at all"
    // case, including combined solves (e.g. MonoFootage with both face and body) where body alone still counts as
    // valid data.
    if (CompletedValue.AnimationDataStatus == EAnimationDataStatus::Produced
        && MetaHumanAnimatorToolsetPrivate::IsFaceProcessingExpected(Performance)
        && Performance->EndFrameToProcess > Performance->StartFrameToProcess
        && NumEligibleFaceFrames > 0
        && Diagnostics.FramesWithAnimationData < NumEligibleFaceFrames)
    {
        CompletedValue.AnimationDataStatus = EAnimationDataStatus::PartiallyProduced;
    }

    Complete(MoveTemp(CompletedValue));
}

void UMetaHumanPerformanceGenerationAsyncResult::Complete(FMetaHumanPerformanceGenerationResult InValue)
{
    if (bFinished)
    {
        return;
    }
    bFinished = true;
    Notifier.Reset();
#if WITH_EDITOR
    if (IsValid(Performance))
    {
        Performance->OnStageProcessingFinished().RemoveAll(this);
        Performance->OnProcessingFinished().RemoveAll(this);
    }
#endif
    MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
    if (IsValid(Performance))
    {
        Performance->RemoveFromRoot();
    }
    RemoveFromRoot();
}

void UMetaHumanPerformanceGenerationAsyncResult::Fail(EPerformanceErrorCode InErrorCode, const FString& InDetail, const FString& InNextAction, const FString& InFieldName)
{
    if (bFinished)
    {
        return;
    }
    bFinished = true;
    Notifier.Reset();
#if WITH_EDITOR
    if (IsValid(Performance))
    {
        Performance->OnStageProcessingFinished().RemoveAll(this);
        Performance->OnProcessingFinished().RemoveAll(this);
    }
#endif
    // InvalidParams needs the offending field named in the label itself, since the enumerator alone
    // does not say which parameter was wrong; every other code's label is the enumerator name verbatim.
    const FString Label = InFieldName.IsEmpty()
        ? MetaHumanAnimatorToolsetPrivate::GetPerformanceErrorCodeName(InErrorCode)
        : FString::Printf(TEXT("%s:%s"), *MetaHumanAnimatorToolsetPrivate::GetPerformanceErrorCodeName(InErrorCode), *InFieldName);
    SetError(FString::Printf(TEXT("[%s] %s %s"), *Label, *InDetail, *InNextAction).TrimEnd());
    if (IsValid(Performance))
    {
        Performance->RemoveFromRoot();
    }
    RemoveFromRoot();
}

void UMetaHumanPerformanceGenerationAsyncResult::CancelPerformance()
{
	if (bFinished)
	{
		return;
	}

	if (IsValid(Performance))
	{
		Performance->CancelPipeline();
	}
}

#undef LOCTEXT_NAMESPACE
