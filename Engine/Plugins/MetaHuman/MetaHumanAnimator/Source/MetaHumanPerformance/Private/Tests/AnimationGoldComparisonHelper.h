// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "AnimationGoldComparisonHelper.generated.h"

class UAnimSequence;
class UDNA;

/** A set of vertices of one evaluated mesh, for which displacement statistics are reported separately */
USTRUCT(BlueprintType)
struct FAnimationGoldComparisonRegion
{
	GENERATED_BODY()

	/** Name of the region, e.g. "lips" or "eyelids" */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	FString Name;

	/** Mesh the vertex indices refer to: a DNA mesh name (head_lod0_mesh) or a short name (head) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	FString MeshName;

	/** Vertex indices in the evaluated mesh at the LOD used for the comparison */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	TArray<int32> VertexIndices;
};

/** Options for UAnimationGoldComparisonHelper::ComputePerFrameDisplacementStats */
USTRUCT(BlueprintType)
struct FAnimationGoldComparisonOptions
{
	GENERATED_BODY()

	/** Rig used to evaluate both animations. If not set, the archetype face DNA (SKM_Face.dna) is used */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	TObjectPtr<UDNA> ReferenceDNA;

	/** LOD of the rig to evaluate */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	int32 LOD = 0;

	/**
	 * Meshes to evaluate, as DNA mesh names (head_lod0_mesh) or short names (head) that are expanded to <name>_lod<LOD>_mesh.
	 * If empty, head, teeth, eyeLeft and eyeRight are used.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> MeshNames;

	/**
	 * Apply the HeadYaw/Pitch/Roll/TranslationX/Y/Z curves to the evaluated vertices so head pose differences are measured in mm.
	 * The curves are a delta in the space of the head bone of the animation's skeleton (see MetaHumanPerformanceExportUtils) and are
	 * applied there, so a head rotation moves the face about the head bone and not about the origin of the rig.
	 * The head rotation and translation differences are reported whether or not this is set
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	bool bApplyHeadPose = true;

	/** Scale from rig vertex units to millimetres. MetaHuman DNA is assumed to be in centimetres */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	float RigUnitsToMillimetres = 10.0f;

	/** Scale from head translation curve units (UE units, cm) to millimetres, for the head translation difference */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	float HeadTranslationUnitsToMillimetres = 10.0f;

	/** Absolute tolerance for key times, in seconds */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	float KeyTimeTolerance = 0.001f;

	/** Report an error if a raw control of the rig has no curve in the animations (the rig would silently evaluate it as 0) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	bool bRequireAllRigControls = true;

	/** Curves to ignore in addition to is_3L, MHFDSVersion and DisableFaceOverride */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> ExcludedCurves;

	/** Optional vertex regions with separate statistics. Every evaluated mesh is always reported as a region */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Testing Helper Tools")
	TArray<FAnimationGoldComparisonRegion> Regions;
};

/** Displacement statistics between the gold and new animation for one frame */
USTRUCT(BlueprintType)
struct FAnimationGoldComparisonFrameStats
{
	GENERATED_BODY()

	/** Time of the frame in the gold animation, in seconds */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	float Time = 0.0f;

	/** False if the frame could not be evaluated or contains non-finite values. The other values are then meaningless */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	bool bValid = false;

	/** Maximum vertex displacement over all evaluated meshes, in mm */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	float MaxMm = 0.0f;

	/** Mean vertex displacement over all evaluated meshes, in mm */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	float MeanMm = 0.0f;

	/** RMS vertex displacement over all evaluated meshes, in mm */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	float RmsMm = 0.0f;

	/** Mesh and vertex index (within that mesh) of the maximum displacement */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	FString MaxMeshName;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	int32 MaxVertexIndex = INDEX_NONE;

	/** Index of the maximum displacement vertex over all evaluated meshes in evaluation order */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	int32 MaxGlobalVertexIndex = INDEX_NONE;

	/** Angle of the relative rotation between the gold and new head pose, in degrees. 0 if there is no head pose */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	float HeadRotationDeltaDeg = 0.0f;

	/** Distance between the gold and new head translation, in mm. 0 if there is no head pose */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	float HeadTranslationDeltaMm = 0.0f;

	/** Per region statistics, in the order of FAnimationGoldComparisonResult::RegionNames, in mm */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<float> RegionMaxMm;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<float> RegionMeanMm;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<float> RegionRmsMm;
};

/** Result of UAnimationGoldComparisonHelper::ComputePerFrameDisplacementStats */
USTRUCT(BlueprintType)
struct FAnimationGoldComparisonResult
{
	GENERATED_BODY()

	/** True if the comparison ran without errors. This says nothing about whether the animations match */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	bool bSuccess = false;

	/** Problems that make the comparison invalid, e.g. missing curves, curves unknown to the rig, mismatched keys or NaN values */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> Errors;

	/** Problems that do not invalidate the comparison */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> Warnings;

	/** Path of the DNA used for evaluation */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	FString ReferenceDNAName;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	int32 LOD = 0;

	/** DNA names of the evaluated meshes */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> MeshNames;

	/** Total number of evaluated vertices per frame */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	int32 NumVertices = 0;

	/** One region per evaluated mesh (short mesh name, e.g. "head") followed by the regions from the options */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> RegionNames;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<int32> RegionNumVertices;

	/** Control curves that were evaluated through the rig */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<FString> ComparedCurveNames;

	/** True if the head pose was applied to the vertices (in head bone space, see FAnimationGoldComparisonOptions::bApplyHeadPose) */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	bool bHeadPoseApplied = false;

	/**
	 * Reference transform in component space of the head bone of the gold animation's skeleton, which the head pose was applied
	 * relative to. Identity if the head pose was not applied or the skeleton has no head bone
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	FTransform HeadBoneTransform = FTransform::Identity;

	/** True if the head pose curves were found and HeadRotationDeltaDeg/HeadTranslationDeltaMm are meaningful */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	bool bHeadPoseCompared = false;

	/** True if the curves were face board (GUI) controls that were converted to raw controls before evaluation */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	bool bGuiControlsConverted = false;

	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Testing Helper Tools")
	TArray<FAnimationGoldComparisonFrameStats> Frames;
};

/**
 * Helpers for the perceptual gold data comparison of MetaHuman Animator automation tests.
 * Animation curves are evaluated through the MetaHuman rig (FMetaHumanEvaluateRig) and compared in face mesh vertex space,
 * so that differences in controls with little influence on the face do not fail the tests.
 * Aggregation and pass/fail decisions are done in Python (perceptual_compare.py).
 */
UCLASS(transient)
class UAnimationGoldComparisonHelper : public UObject
{
	GENERATED_BODY()

public:

	/**
	 * Evaluate the control curves of the gold and new animation through the rig at every key time of the gold control and head pose curves and
	 * return per-frame vertex displacement statistics in mm. Structural problems (missing curves, curves unknown to the rig,
	 * different key counts or times, non-finite values) are returned in Errors and make bSuccess false.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Testing Helper Tools")
	static FAnimationGoldComparisonResult ComputePerFrameDisplacementStats(const UAnimSequence* InGold, const UAnimSequence* InNew, const FAnimationGoldComparisonOptions& InOptions);

	/**
	 * Write all float curves of an animation sequence, sampled at the union of the key times of its control and head pose curves, to a JSON fixture
	 * that perceptual_compare.load_fixture can read without the editor. Non-finite values are written as null.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Testing Helper Tools")
	static bool ExportAnimSequenceToFixture(const UAnimSequence* InAnimSequence, const FString& InJsonPath, const TMap<FString, FString>& InMeta);

	/**
	 * Estimate the influence of every raw control of the rig as the maximum vertex displacement in mm per unit control change,
	 * by finite differences around the neutral pose and up to InNumOperatingFrames frames of InOperatingSequence (optional).
	 * Used for diagnostics only. Writes JSON to InJsonPath if it is not empty.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Testing Helper Tools")
	static bool ComputeControlInfluenceTable(UDNA* InDNA, int32 InLOD, const TArray<FString>& InMeshNames, const UAnimSequence* InOperatingSequence,
											 int32 InNumOperatingFrames, float InDelta, float InRigUnitsToMillimetres, const FString& InJsonPath,
											 TMap<FString, float>& OutWeights);

	/**
	 * Replace the keys of float curves of an animation sequence, for tests that need a changed copy of an animation (the sensitivity
	 * sweep of replay_gold_comparison.py). InNumKeys has the number of keys of each curve of InCurveNames; InTimes and InValues hold the
	 * keys of all curves one after the other. The curves must exist. A curve whose number of keys does not change keeps the interpolation
	 * and tangents of its keys. The animation sequence is changed in memory, it is not saved. Returns false if nothing or not everything was set.
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Testing Helper Tools")
	static bool SetFloatCurveKeys(UAnimSequence* InAnimSequence, const TArray<FString>& InCurveNames, const TArray<int32>& InNumKeys,
								  const TArray<float>& InTimes, const TArray<float>& InValues);

	/** Load a .dna file into a transient UDNA, e.g. to use the identity DNA as the reference rig. Returns null on failure */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Testing Helper Tools")
	static UDNA* LoadDNAFromFile(const FString& InDNAFilePath);

	/**
	 * Describe the environment the test runs in, so gold data can record where it was made and a comparison can tell whether it runs
	 * on that same environment. Keys: "gpu" (RHI adapter name), "gpu_vendor_id", "gpu_device_id", "driver" (user driver version),
	 * "driver_internal", "rhi", "compiler", "os", "cpu" (CPU brand), "engine_version" (includes the changelist, 0 on build machines).
	 */
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Testing Helper Tools")
	static TMap<FString, FString> GetTestEnvironment();
};
