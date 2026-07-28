// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	enum class EUAFMontageTransitionState : uint8
	{
		BlendActive,
		BlendCompleteToTarget,
		BlendCompleteToSource
	};
	
	struct FMontagePoseData
	{
		// If the montage segment is looping.
		bool bIsLooping = false;
		
		// The position of the animation of the current montage segment.
		float AnimPosition = 0.0f;
		
		// The delta time record created for the animation of the current montage segment.
		FDeltaTimeRecord DeltaTimeRecord = FDeltaTimeRecord();
		
		// The animation sequence being played by the current montage segment.
		TWeakObjectPtr<UAnimSequence> WeakAnimationSequence = nullptr;
	};
	
	struct FMontageBlendData
	{
		// If the montage is additive, which drives how the animation will be applied.
		bool bIsAdditive = false;
		
		// If the montage is blending out, used to control transition completion.
		bool bIsBlendingOut = false;
		
		// The montage weight normalized across all montages playing within the same slot.
		float NormalizedMontageWeight = 0.0f;
		
		// The skeleton used for skeleton based blend profiles, if used.
		TWeakObjectPtr<const USkeleton> Skeleton = nullptr;
		
		// Bone weights normalized similar to the montage weight across all montages playing in the same slot. 
		// Used if any montages with blend profiles are active.
		TArray<float> NormalizedBoneWeights;
		
		const USkeleton* GetSkeleton() const
		{
			return Skeleton.IsValid() ? Skeleton.Get() : nullptr;
		}
	};
	
	struct IUAFMontageSlotContainerNode
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFMontageSlotContainerNode"));

		virtual ~IUAFMontageSlotContainerNode() = default;
		
		virtual const FMontageBlendData* GetMontageBlendData(const int32 MontageInstanceID) = 0;
		virtual const FMontagePoseData* GetMontagePoseData(const int32 MontageInstanceID) = 0;
	};
	
	struct IUAFMontageTransitionNode 
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFMontageTransitionNode"));

		virtual ~IUAFMontageTransitionNode() = default;
		
		// Returns the current state of the transition
		// They are either actively blending or the source or target has been fully blended in
		virtual EUAFMontageTransitionState GetMontageTransitionState() const = 0;
		
		// Returns if the transition handles additive animations
		virtual bool IsAdditive() const = 0;
		
		// Replaces the source node of this transition with the passed in node
		// Returns the previous source node
		virtual FUAFAnimNodePtr SetSourceNode(FUAFAnimNodePtr NewSource) = 0;
		
		virtual FUAFAnimNodePtr PruneTarget() = 0;
		virtual FUAFAnimNodePtr PruneSource() = 0;
	};
	
	struct IUAFMontageDataNode 
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFMontageDataNode"));

		virtual ~IUAFMontageDataNode() = default;
		
		// Returns the unique ID for the montage associated with this node
		virtual int32 GetMontageInstanceID() const = 0;
	};
	
}

#undef UE_API
