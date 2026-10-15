// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"
#include "FrameRange.h"
#include "Misc/Timecode.h"
#include "MetaHumanPerformance.h"
#include "AudioDrivenAnimationConfig.h"
#include "SpeechAnimationSolverTypes.h"
#include "MetaHumanAnimatorPerformanceTypes.generated.h"

class UMetaHumanIdentity;
class UMetaHumanFaceContourTrackerAsset;
class UMetaHumanFaceAnimationSolver;

/** Requested performance input type. The model selects this from InspectFootageForPerformance facts or asks the user when the facts require a choice. */
UENUM(BlueprintType)
enum class EPerformanceRequestedInputType : uint8
{
    /** Invalid until the model selects a concrete input type from inspection facts or the user selects one. */
    Unknown,

    /** Request depth-footage solving. It is rejected with [DepthSolveUnavailable] when the depth solve path is unavailable and with [MissingIdentity] when a required Identity is missing. */
    DepthFootage,

    /**
     * Request mono image/video solving. A view index is required when the supplied footage has more than one view;
     * it is rejected with [InvalidCameraIndex] when no valid view index is supplied.
     * Face solving runs in this mode without a MetaHuman Identity, so Params.Identity is not required here.
     * Body solving is also available in this mode when bBodySolveAvailable is true.
     */
    MonoFootage,

    /**
     * Request audio-driven solving. The animation is driven by an audio source (either the footage's embedded audio track
     * or a configured sound wave) and image sequences are not solved. For footage solves, select it when bHasAudio is true
     * and no usable view is available. It is rejected with [InputUnavailable] when usable audio is absent.
     */
    Audio
};

/** Semantic pipeline stage label. Raw pipeline stage indices are never exposed. */
UENUM(BlueprintType)
enum class EPerformanceStageLabel : uint8
{
    /** The stage does not map to a known pass. Treat the stage as unlabeled rather than assuming a specific pass. */
    Unknown,

    /** Face tracking and solve pass. */
    FaceSolve,

    /** Literal mesh post-processing pass. */
    MeshPostProcessing,

    /** Literal animation filtering pass. */
    AnimationFiltering,

    /** Body tracking pass. The external tracker owns internal details; do not expose raw tracker stage indices. */
    BodySolve,

    /** Audio-to-animation solve pass. */
    AudioSolve
};

/**
 * Terminal error contract:
 * - Fail() reports pre-pipeline errors through the inherited Error string: [Label] detail next-action. InvalidParams includes the field as [InvalidParams:FieldName].
 * - Complete() reports pipeline completion, failure, or cancellation in Value. ErrorCode classifies the result; ErrorMessage contains [Label] Stage=<stage>; Node=<node>; Code=<code>; Message=<message>; NextAction gives recovery.
 * - Stage is the semantic stage published by OnStageProcessingFinished; use Unknown when none was published.
 * - PipelineFailed, PipelineAborted, and UnknownPipelineError use Complete(). PipelineStartFailed may use Fail() for synchronous rejection or Complete() for a reported StartError. AssetCreationFailed uses Fail().
 */
UENUM(BlueprintType)
enum class EPerformanceErrorCode : uint8
{
    /** Success; no classified error. */
    None,

    /** Caller fault. Footage is null or invalid. */
    InvalidInput,

    /** Caller fault. A named parameter is invalid; ErrorMessage names the field. */
    InvalidParams,

    /** Caller/source fault. The requested input type lacks required source data. */
    InputUnavailable,

    /** Environment fault. Depth solving was requested but the capability is unavailable. */
    DepthSolveUnavailable,

    /** Environment/request fault. Body tracking was requested but the tracker capability is unavailable. */
    BodySolveUnavailable,

    /** Caller fault. Resolved DepthFootage requires a valid Identity. */
    MissingIdentity,

    /** Caller fault. A supplied CameraIndex does not identify a supplied footage view. Generate auto-selects index 0 for single-view MonoFootage when omitted; Process preserves its existing camera when omitted. */
    InvalidCameraIndex,

    /** Caller fault. AudioChannelIndex is outside the channel range of the audio source consumed by the solve. */
    InvalidAudioChannelIndex,

    /** Caller fault. A processing or excluded range is invalid or overlapping. */
    InvalidFrameRange,

    /** Engine/state fault. Setup prevented the pipeline from starting. */
    PipelineStartFailed,

    /** Pipeline fault. Processing started and then failed. */
    PipelineFailed,

    /** Not a fault. Processing started and was cancelled before it finished, so no complete animation was produced. Unlike the other pipeline codes, retrying with the same inputs is safe. */
    PipelineAborted,

    /** Engine/project fault. The Performance asset could not be created. */
    AssetCreationFailed,

    /** Unknown fault. The lower-layer diagnostic is preserved verbatim in ErrorMessage. */
    UnknownPipelineError
};

/** Whether usable animation data was produced, and if not, why. */
UENUM(BlueprintType)
enum class EAnimationDataStatus : uint8
{
    /** Valid animation data was produced for every processed frame. */
    Produced,

    /**
     * Valid animation data was produced, but only for some of the processed frames. The result is usable and the
     * asset is preserved; read Diagnostics for how many frames carry animation and why the rest do not. Do not
     * report this to the user as a clean solve.
     */
    PartiallyProduced,

    /** Processing completed but produced no valid animation data; read the reason, do not treat this as an empty successful solve. */
    NoValidAnimationData,

    /** Animation-data production failed; read the classified error and lower-layer details. */
    Failed
};

/** Audio-specific solve options toggleable via EnableOptions/DisableOptions on FMetaHumanPerformanceAudioParams. */
UENUM(BlueprintType)
enum class EPerformanceAudioSolveOption : uint8
{
    /** Downmix multi-channel audio to mono before feeding the speech solver. On by default. */
    DownmixChannels,

    /** Procedurally synthesize eye blinks during speech solving. On by default. */
    GenerateBlinks,

    /** Synthesize natural head motion from speech inflection. On by default. */
    HeadMovement
};

/** Individually toggleable processing options for Generate/Process. See EnableOptions/DisableOptions on FMetaHumanPerformanceParams for override-vs-baseline semantics. */
UENUM(BlueprintType)
enum class EPerformanceSolveOption : uint8
{
    BodyTracking,

    /** On by default for a newly created Performance. To generate body-only animation, add this to DisableOptions rather than assuming it must be enabled. */
    FaceTracking,
    Preview,
    Filtering,
    TongueSolve,
    PerVertexSolve,
    RealtimeAudio,
    DownmixChannels,
    GenerateBlinks,
    Diagnostics
};

/**
 * Universal frame-range and channel-selection parameters shared between footage and audio performance parameter structs.
 * Pass {} to accept all documented defaults. Never substitute 0 for omitted numeric fields.
 */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceBaseParams
{
    GENERATED_BODY()

    /**
     * Default: INDEX_NONE (default handling).
     * When audio downmixing is disabled (either on the asset or via DisableOptions), selects the zero-based audio channel
     * index [0, NumChannels-1] of the consumed audio source. Applies to audio-only speech solves and footage tongue tracking.
     * An explicit value outside this range fails with [InvalidAudioChannelIndex].
     */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    int32 AudioChannelIndex = INDEX_NONE;

    /**
     * Default: false. When ExcludedFrameRanges is non-empty, the supplied ranges always replace existing user exclusions.
     * Setting bClearExcludedFrameRanges = true clears all existing exclusions even when ExcludedFrameRanges is empty (allowing
     * all exclusions to be removed without specifying new ones).
     */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    bool bClearExcludedFrameRanges = false;

    /**
     * Optional. Default: {-1,-1} means process the full source duration. If supplied, bounds are HALF-OPEN [StartFrame, EndFrame):
     * StartFrame is processed, EndFrame is not, and the frame count is EndFrame - StartFrame. StartFrame must be non-negative and
     * EndFrame must be strictly greater than StartFrame; an empty range such as {0,0} processes no frames and fails with [InvalidFrameRange].
     */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    FFrameRange ProcessingFrameRange;

    /**
     * Default: empty. Exclude these frame ranges from processing. Bounds are INCLUSIVE [StartFrame, EndFrame]: both StartFrame
     * and EndFrame are excluded. Each range must be valid, within ProcessingFrameRange/source duration, and non-overlapping;
     * otherwise fails with [InvalidParams:ExcludedFrameRanges].
     */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TArray<FFrameRange> ExcludedFrameRanges;
};

/**
 * Parameters for footage-driven MetaHuman Performance animation generation and processing.
 * Inherits universal range and channel parameters from FMetaHumanPerformanceBaseParams.
 */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceParams : public FMetaHumanPerformanceBaseParams
{
    GENERATED_BODY()

    /** REQUIRED. Select a concrete input type using InspectFootageForPerformance, or ask the user. Unknown is rejected. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    EPerformanceRequestedInputType InputType = EPerformanceRequestedInputType::Unknown;

    /** REQUIRED when resolved input is DepthFootage: obtain a valid Identity from the user before calling. Default: nullptr is valid only for MonoFootage or Audio. Missing Identity fails [MissingIdentity] if this precondition is not met. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TObjectPtr<UMetaHumanIdentity> Identity = nullptr;

    /** DepthFootage only. Optional contour tracker override. Default: nullptr; Generate uses the default generic tracker, Process preserves the existing tracker. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TObjectPtr<UMetaHumanFaceContourTrackerAsset> Tracker = nullptr;

    /** DepthFootage only. Optional animation solver override. Default: nullptr; Generate uses the default generic solver, Process preserves the existing solver. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TObjectPtr<UMetaHumanFaceAnimationSolver> Solver = nullptr;

    /** Default: INDEX_NONE, meaning no camera decision has been made. Generate requires a valid inspected MonoFootage view index; Process preserves the existing camera when omitted. The model or user must decide when a camera is required. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    int32 CameraIndex = INDEX_NONE;

    /** Default: empty. Enable listed options; unlisted options preserve the baseline configuration. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TArray<EPerformanceSolveOption> EnableOptions;

    /** Default: empty. Disable listed options; unlisted options preserve the baseline configuration. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TArray<EPerformanceSolveOption> DisableOptions;
};

/**
 * Dedicated parameters for audio-driven MetaHuman Performance animation generation.
 * Inherits universal range and channel parameters from FMetaHumanPerformanceBaseParams.
 */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceAudioParams : public FMetaHumanPerformanceBaseParams
{
    GENERATED_BODY()

    /** Default: empty. Explicitly enable listed audio solve options. Unlisted options preserve baseline (all on by default). */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TArray<EPerformanceAudioSolveOption> EnableOptions;

    /** Default: empty. Explicitly disable listed audio solve options (DownmixChannels, GenerateBlinks, HeadMovement). */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    TArray<EPerformanceAudioSolveOption> DisableOptions;

    /** Default: FullFace. Restricts generated animation curves to either the entire face (FullFace) or mouth blendshapes only (MouthOnly). */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    EAudioDrivenAnimationOutputControls OutputControls = EAudioDrivenAnimationOutputControls::FullFace;

    /** Default: AutoDetect. Emotional mood bias applied to facial expression solving. AutoDetect infers mood from speech inflection. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    EAudioDrivenAnimationMood Mood = EAudioDrivenAnimationMood::AutoDetect;

    /** Default: 1.0f. Multiplier controlling the prominence of detected or selected mood expressions. Valid range is [0.0, 1.0]. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    float MoodIntensity = 1.0f;
};

/** Destination package path and asset name for generated Performance assets. Pass {} or empty strings to use documented defaults. */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceOutputLocation
{
    GENERATED_BODY()

    /** Content folder for the Performance asset, as a long package path. Default: empty, which saves beside the source asset (footage or audio). Either use the default or ask the user. Invalid explicit values fail [InvalidParams:AssetPath]. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    FString AssetPath;

    /** Name of the Performance asset. Default: empty, which derives PERF_<SourceName> from the source footage or audio asset. Either use the default or ask the user. Invalid explicit values or name collisions fail [InvalidParams:AssetName]. */
    UPROPERTY(BlueprintReadWrite, Category="MetaHuman Performance")
    FString AssetName;
};

/** Facts about one actual source view. Values are observed from the supplied footage; empty strings, zero dimensions, and an invalid frame rate mean the fact could not be read, not an observed zero. */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceViewFacts
{
    GENERATED_BODY()

    /** Actual source view index accepted by generation's mono view parameter. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 Index = INDEX_NONE;

    /** Stable display name from the supplied view. Empty means the name could not be resolved from the supplied footage; the remaining facts for this view are still valid. Address the view by Index rather than by name in that case. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString Name;

    /** Full source path of the view's image sequence. Empty only when the path could not be resolved. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString SourcePath;

    /** Observed image width in pixels. Zero means the dimensions could not be read from the sequence. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 Width = 0;

    /** Observed image height in pixels. Zero means the dimensions could not be read from the sequence. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 Height = 0;

    /** Effective source frame rate when valid. An invalid rate means unavailable; suspicious-rate detection remains handled by the source-rate validation path rather than a separate status field. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FFrameRate FrameRate;

    /** Effective start timecode for this view. Default: 00:00:00:00, which is also a legal observed value. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FTimecode StartTimecode;
};

/**
 * Observed source facts and current capability availability for the supplied footage. This result contains facts only: no recommendations, rankings, alternatives, or prose advice.
 * Read sentinel values before using facts: empty strings, zero dimensions, zero counts, invalid rates, and an invalid {-1,-1} frame range mean unavailable rather than observed zero.
 */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceFootageInspection
{
    GENERATED_BODY()

    /** One entry per actual view, preserving source order. Do not infer views from a count. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    TArray<FMetaHumanPerformanceViewFacts> Views;

    /** Number of observed depth sequences. Zero means no depth sequences were observed. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 DepthSequenceCount = 0;

    /** Whether supplied calibration declares a depth camera; this is a declared fact, not proof that the solve capability is installed. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bCalibrationDeclaresDepthCamera = false;

    /** Whether usable audio is observed in the supplied footage. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bHasAudio = false;

    /** Intrinsic source frame range when available without processing. Bounds are HALF-OPEN [StartFrame, EndFrame): EndFrame is one past the last frame. An invalid {-1,-1} range means unavailable. Copy this value directly into FMetaHumanPerformanceParams::ProcessingFrameRange, which uses the same convention. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FFrameRange FrameRange;

    /** Frame count when it is an intrinsic source fact available without processing. Zero means unavailable or no frames; do not infer a count when the frame range is invalid. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 FrameCount = 0;

    /** Whether the depth-solve path is available in the current environment. This is an environment capability, not a claim about the footage. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bDepthSolveAvailable = false;

    /** Whether the body tracker capability is available. This is an environment capability, not a claim about the footage. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bBodySolveAvailable = false;

    /**
     * Whether face solving is available in the current environment. Always true: the mono face solve has no plugin or
     * modular-feature gate, so there is no capability to query. Depth-based face solving is gated separately by
     * bDepthSolveAvailable.
     */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bFaceSolveAvailable = true;

    /** Set only for classified inspection failure; successful inspection has None. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    EPerformanceErrorCode ErrorCode = EPerformanceErrorCode::None;

    /** Classified inspection failure detail, including what failed and ownership. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString ErrorMessage;

    /** Concrete recovery for a classified inspection failure. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString NextAction;
};

/** Diagnostic output, describing the quality of a completed solve. Present only on a successful run, where FramesWithAnimationData and FramesWithBodyAnimationData are always populated; bDepthDiagnosticsIndicateIssue and Summary are only meaningful for DepthFootage when bSkipDiagnostics is false. */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceDiagnostics
{
    GENERATED_BODY()

    /** Number of frames containing valid facial animation controls (e.g. non-tongue facial expressions). A frame counts when its face AnimationData map contains facial expression curves; zero-valued entries still count. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 FramesWithAnimationData = 0;

    /** Number of frames carrying solved body animation. A frame counts when its BodyAnimationData map has at least one bone transform. Reads zero when body tracking was not requested, was unavailable, or produced no solved transforms. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    int32 FramesWithBodyAnimationData = 0;

    /** Whether UMetaHumanPerformance's own depth-map thresholds (face coverage, face width, scale-vs-Identity) flagged an issue. False when not evaluated (non-depth input or bSkipDiagnostics). Read Summary for the specific reason and remedy. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bDepthDiagnosticsIndicateIssue = false;

    /** Diagnostic warning summary returned by UMetaHumanPerformance. Empty when no warning was produced. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString Summary;
};

/**
 * One report per actual semantic StageLabel and FrameRange pair.
 * Reports are appended as stages finish, so the array records how far the operation got.
 * A stage report carries no error fields: the pipeline stops at its first failure, so at most one
 * stage can fail per operation and the single classified failure is reported once on the enclosing
 * result. Read the result's ErrorCode, ErrorMessage, and NextAction for the reason.
 */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceStageReport
{
    GENERATED_BODY()

    /** Semantic label only: Unknown, FaceSolve, MeshPostProcessing, AnimationFiltering, BodySolve, or AudioSolve. Raw indices never appear. Unknown means the stage could not be mapped to a known semantic pass. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    EPerformanceStageLabel StageLabel = EPerformanceStageLabel::Unknown;

    /** Actual independent range represented by this report. Bounds are HALF-OPEN [StartFrame, EndFrame): EndFrame is one past the last frame covered. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FFrameRange FrameRange;

    /**
     * Whether this stage ran to completion. Only the final report can be false, and only when the
     * operation failed during that stage; read the result's ErrorCode and ErrorMessage for the reason.
     * A completed stage does not by itself mean the operation succeeded: read the result's bSucceeded.
     */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bCompleted = false;

    /** Measured duration for this stage/range. Meaningful even when bCompleted is false: it is the time spent before the stage failed. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    double DurationSeconds = 0.0;
};

/**
 * The complete result of one generation operation. Properties are reflected in declaration order.
 * Diagnostics are present on every successful run, including MonoFootage and Audio runs. Depth-map diagnostic fields are meaningful only when the operation resolved to DepthFootage and bSkipDiagnostics was false. Diagnostics are unset on failed or cancelled runs.
 */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceGenerationResult
{
    GENERATED_BODY()

    /** True only when the complete operation resolved successfully; terminal classified failures remain false. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    bool bSucceeded = false;

    /** Stable typed terminal classification. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    EPerformanceErrorCode ErrorCode = EPerformanceErrorCode::None;

    /** What failed, who owns it, and lower-layer node/code/message where available. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString ErrorMessage;

    /** Concrete recovery or escalation action. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FString NextAction;

    /** Soft object path of the created or processed Performance asset. May remain set on failure when the asset exists. Default: empty. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    FSoftObjectPath PerformanceAssetPath = FSoftObjectPath();

    /** Actual resolved type on success and whenever a gate resolved it before failing. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    EDataInputType ResolvedInputType = EDataInputType::MonoFootage;

    /** Whether usable animation was produced in full, produced only for some frames, absent, unavailable, or failed, with a reason. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    EAnimationDataStatus AnimationDataStatus = EAnimationDataStatus::NoValidAnimationData;

    /**
     * Uncapped. One report per actual semantic StageLabel and FrameRange pair; no fabricated report for skipped
     * stages and no truncation flag. An empty array on failure means the operation failed before any stage started.
     * A trailing report with bCompleted false names the stage the operation failed in.
     */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    TArray<FMetaHumanPerformanceStageReport> StageReports;

    /** Total operation duration when available. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    double TotalDurationSeconds = 0.0;

    /** Unset on a failed or cancelled run - there is no partial or default diagnostics to read. Depth-map fields are meaningful only when the supplied Footage resolved to DepthFootage and bSkipDiagnostics was false. */
    UPROPERTY(BlueprintReadOnly, Category="MetaHuman Performance")
    TOptional<FMetaHumanPerformanceDiagnostics> Diagnostics;
};
