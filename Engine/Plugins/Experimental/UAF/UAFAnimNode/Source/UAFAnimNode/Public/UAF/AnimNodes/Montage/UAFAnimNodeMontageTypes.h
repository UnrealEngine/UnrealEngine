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
		bool bIsLooping = false;
		float AnimPosition = 0.0f;
		FDeltaTimeRecord DeltaTimeRecord = FDeltaTimeRecord();
		TWeakObjectPtr<UAnimSequence> WeakAnimationSequence = nullptr;
	};
	
	struct FMontageBlendData
	{
		bool bIsAdditive = false;
		bool bIsBlendingOut = false;
		float MontageWeight = 0.0f;
		TWeakObjectPtr<const USkeleton> Skeleton = nullptr;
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
