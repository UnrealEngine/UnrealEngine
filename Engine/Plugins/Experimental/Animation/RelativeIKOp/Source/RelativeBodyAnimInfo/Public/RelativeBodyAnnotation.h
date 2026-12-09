// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Engine/AssetUserData.h"
#include "Math/Vector.h"
#include "RelativeBodyAnimAttributes.h"
#include "Templates/TypeHash.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "RelativeBodyAnnotation.generated.h"

#define UE_API RELATIVEBODYANIMINFO_API

class UAnimSequence;
class UVariableFrameStrippingSettings;

/** The baked Relative IK annotation of one source sequence: its graph and the pair points sampled over its length */
USTRUCT()
struct FRelativeBodyAnnotation
{
	GENERATED_BODY()

	UPROPERTY()
	FRelativeBodyGraphData Graph;

	/** Sample times in seconds, ascending */
	UPROPERTY()
	TArray<float> SampleTimes;

	/** One point per graph edge node for each sample, sample after sample */
	UPROPERTY()
	TArray<FVector3f> SamplePairPoints;

	/** Whether the graph is consistent, there is at least one sample, the times ascend and every sample has a point per edge node: what SampleFrame relies on */
	UE_API bool IsValid() const;

	/** Interpolates the pair points at Time the way an attribute curve of FRelativeBodyFrameData evaluates. False if there is nothing to sample. */
	UE_API bool SampleFrame(float Time, FRelativeBodyFrameData& OutFrame) const;

#if WITH_EDITOR
	/** Drops the samples their two neighbours already imply, as the sequence does to baked attribute keys (FAttributeCurve::RemoveRedundantKeys), so held poses cost no samples */
	UE_API void RemoveRedundantSamples();

	/** The same graph with NumSamples samples spaced evenly over the same time span, the first and last at the original times. NumSamples must be at least two. */
	UE_API FRelativeBodyAnnotation Resample(int32 NumSamples) const;
#endif
};

/** A sequence's annotation, in its own package ("<Sequence>_RelIK") so it can be loaded apart from the sequence */
UCLASS(MinimalAPI)
class URelativeBodyAnnotationData : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FRelativeBodyAnnotation Annotation;

#if WITH_EDITORONLY_DATA
	/** The sequence this annotation was baked from; a bake of another sequence does not write here */
	UPROPERTY(VisibleAnywhere, Category = "Relative IK")
	TSoftObjectPtr<UAnimSequence> SourceSequence;

	/**
	 * The source sequence's frame stripping settings when it was baked, and whether it allowed stripping and had enough keys for it. Cooks reduce the
	 * samples the way they reduce the sequence's attribute curves, resolving the settings under the frame attribute's name (FRelativeBodyFrameData) so its
	 * per-platform configuration keeps applying.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Relative IK")
	TObjectPtr<UVariableFrameStrippingSettings> FrameStrippingSettings;

	UPROPERTY(VisibleAnywhere, Category = "Relative IK")
	bool bAllowFrameStripping = true;
#endif

	UE_API virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
private:
	/** How many samples a cook for PlatformName keeps, or INDEX_NONE to keep them all */
	int32 GetStrippedSampleCount(FName PlatformName) const;
#endif
};

/** Keeps an annotated sequence's annotation loaded with it */
UCLASS(MinimalAPI)
class URelativeBodyAnnotationUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Relative IK")
	TObjectPtr<URelativeBodyAnnotationData> Annotation;
};

/**
 * Attribute baked on annotated sequences in place of the annotation: the annotation asset the pose comes from and the time in it. Two keys, at the
 * start and the end of the sequence, interpolate to the sequence time. It blends like the annotation did (the highest-weighted value wins) and is
 * plain data to copy; on disk the path serializes as a soft object path, so moving the asset redirects it and the cooker follows the reference.
 */
USTRUCT()
struct FRelativeBodyAnnotationRef
{
	GENERATED_BODY()

	UPROPERTY()
	FTopLevelAssetPath Annotation;

	UPROPERTY()
	float Time = 0.f;

	UE_API bool Serialize(FArchive& Ar);

	/**
	 * Hashed by the path's text, in one case since names compare in any: the data model folds this into the raw data GUID and the compression DDC key,
	 * which outlive the process-local FName indices and casing
	 */
	friend uint32 GetTypeHash(const FRelativeBodyAnnotationRef& Ref)
	{
		return HashCombineFast(GetTypeHash(Ref.Annotation.ToString().ToLower()), GetTypeHash(Ref.Time));
	}

	static UE_API const FName& GetAttributeName();
};

template<> struct TIsPODType<FRelativeBodyAnnotationRef> { enum { Value = true }; };
template<> struct TStructOpsTypeTraits<FRelativeBodyAnnotationRef> : TStructOpsTypeTraitsBase2<FRelativeBodyAnnotationRef>
{
	enum { WithSerializer = true, WithZeroConstructor = true };
};

namespace UE::Anim
{
	template<> struct TAttributeTypeTraits<FRelativeBodyAnnotationRef> : TAttributeTypeTraitsBase<FRelativeBodyAnnotationRef>
	{
		enum { IsBlendable = true, WithCustomBlendOperator = true, StepInterpolate = false };
	};
}

/** The annotation a retarget op last resolved its source pose's FRelativeBodyAnnotationRef to, so the asset is only looked up when the pose names another */
struct FRelativeBodyAnnotationCache
{
	FTopLevelAssetPath Path;
	TWeakObjectPtr<const URelativeBodyAnnotationData> Annotation;
};

#undef UE_API
