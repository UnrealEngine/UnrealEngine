// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FCompactPose;
struct FBlendedCurve;
struct FBoneContainer;
class UAnimSequenceBase;

namespace UE::Anim { struct FStackAttributeContainer; }

/**
 * Optional interface that callers of UBlendSpace::GetAnimationPose can provide
 * to cache individually-evaluated animation sample poses. The blend space will
 * call GetCachedPose() before evaluating each non-nested sample; on a miss it
 * evaluates normally and calls StoreCachedPose() so the caller can retain it.
 *
 * Implementations own the storage and define the eviction policy.
 */
class IBlendSpacePoseCache
{
public:
	virtual ~IBlendSpacePoseCache() = default;

	/**
	 * Attempt to retrieve a previously cached pose.
	 *
	 * @param InAnimation     The animation sequence being sampled.
	 * @param InTime          The clamped playback time.
	 * @param InBoneContainer The bone container (encodes skeleton + LOD).
	 * @param OutPose         [out] Filled with cached bone transforms on hit.
	 * @param OutCurve        [out] Filled with cached curves on hit.
	 * @param OutAttributes   [out] Filled with cached attributes on hit.
	 * @return true if a valid cached pose was found and the out-params were populated.
	 */
	virtual bool GetCachedPose(
		const UAnimSequenceBase* InAnimation,
		float InTime,
		const FBoneContainer& InBoneContainer,
		FCompactPose& OutPose,
		FBlendedCurve& OutCurve,
		UE::Anim::FStackAttributeContainer& OutAttributes) = 0;

	/**
	 * Store a freshly evaluated pose so that future GetCachedPose calls can return it.
	 *
	 * @param InAnimation     The animation sequence that was sampled.
	 * @param InTime          The clamped playback time.
	 * @param InBoneContainer The bone container (encodes skeleton + LOD).
	 * @param InPose          The evaluated bone transforms.
	 * @param InCurve         The evaluated curves.
	 * @param InAttributes    The evaluated attributes.
	 */
	virtual void StoreCachedPose(
		const UAnimSequenceBase* InAnimation,
		float InTime,
		const FBoneContainer& InBoneContainer,
		const FCompactPose& InPose,
		const FBlendedCurve& InCurve,
		const UE::Anim::FStackAttributeContainer& InAttributes) = 0;
};
