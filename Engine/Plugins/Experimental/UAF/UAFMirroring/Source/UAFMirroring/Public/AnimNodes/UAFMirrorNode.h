// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "AnimOps/UAFMirrorAnimOp.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodes/IUAFRootMotionProvider.h"
#include "UAF/PoseAttribute/IUAFPoseAttributeProvider.h"
#include "UAF/PoseAttribute/UAFPoseAttributeRequestComponent.h"

#include "UAFMirrorNode.generated.h"

class UMirrorDataTable;

#define UE_API UAFMIRRORING_API

namespace UE::UAF
{
	// Anim node shared data to mirror a pose (and related info)
	USTRUCT(DisplayName = "Mirror")
	struct FUAFMirrorNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()
		
		// SETUP PARAMETERS
		
		// Whether to perform mirror pass
		UPROPERTY(EditAnywhere, Category = Properties, meta=(DisplayName = "Mirror", ShowOnNode))
		FBindableBool bShouldMirror = true;

		// Data table to map bones/curves/notifies/markers/etc to their mirrored counterpart
		UPROPERTY(EditAnywhere, Category = Properties, meta=(ShowOnNode))
		TObjectPtr<UMirrorDataTable> MirrorDataTable = nullptr;
	
		// FILTER PARAMETERS

		// Whether to mirror bone transforms
		UPROPERTY(EditAnywhere, Category = Properties, meta=(DisplayName = "Bones"))
		bool bShouldMirrorBones = true;

		// Whether to mirror animation curves
		UPROPERTY(EditAnywhere, Category = Properties, meta=(DisplayName = "Curves"))
		bool bShouldMirrorCurves = true;

		// Whether to mirror attributes
		UPROPERTY(EditAnywhere, Category = Properties, meta=(DisplayName = "Attributes"))
		bool bShouldMirrorAttributes = true;
		
		// Whether to modify Phase for Syncronization when mirroring
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bShouldMirrorPhase = true;
		
		// Phase offset to apply
		UPROPERTY(EditAnywhere, Category = Properties, meta =(EditCondition = bShouldMirrorPhase))
		float MirroredPhaseOffset = 0.5f;
	
		
		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};
	
	// Runtime instance of the mirroring node
	struct FUAFMirrorNode
		: public FUAFModifierAnimNode
		, public IUAFAnimNodeTimeline
		, public IUAFRootMotionProvider
		, public IUAFPoseAttributeProvider
		, public IUAFNodeComponentCaches<FUAFPoseAttributeRequestComponent>
	{
	public:
		typedef FUAFMirrorNodeDesc DescType;

		UE_API FUAFMirrorNode(FUAFAnimGraphUpdateContext& Context, const FUAFMirrorNodeDesc& InData, const FUAFAnimNodePtr& Child = nullptr);

		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		
		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// Called by MakeAnimNode. A mirror created with a player goes inside the player's implicit notify injection site,
		// so that a modifier spawned there can run after it. Created with a blend space, it goes over each sample instead.
		UE_API static void PostMakeAnimNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr& InOutNode);

		// IUAFAnimNodeTimeline impl
		UE_API virtual void GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const override;
		UE_API virtual FPhaseValue ComputePhaseVelocity(float DeltaTime) override;
		UE_API virtual void SetTimelineInitParams(const FUAFAnimNodeTimelineInitParams& InitParams) override;
		
		/**
		 * Returns the root motion of the provider below, mirrored the way this node's AnimOp mirrors the pose.
		 * This node answers IUAFRootMotionProvider whenever a provider is below, whether or not it mirrors.
		 * It answers IUAFAnimNodeTimeline only when bShouldMirrorPhase is set, so a consumer that pairs root motion with a timeline must search below this node.
		 * Returns the root motion unchanged when the AnimOp leaves the pose's root motion alone.
		 * Returns identity when the last search found no provider below.
		 */
		UE_API virtual FTransform ExtractRootMotion(float StartTime, float DeltaTime, bool bAllowLooping) const override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		
		// Inlined operation for node
		FUAFMirrorAnimOp MirrorAnimOp;
		
		// Instanced node data
		const FUAFMirrorNodeDesc& Data;

		// The root motion provider below this node. ExtractRootMotion mirrors its root motion.
		// GetInterface sets it, and PostUpdate finds it again every update after that.
		// Consumers hold this node across updates, and a transition below can destroy the provider.
		const IUAFRootMotionProvider* ChildRootMotionProvider = nullptr;

		FUAFAnimNodeTimelineState TimelineState;
		
		float RestoreTargetPhase = 0;
		bool bSetTargetPhase = false;
		bool bIsRootMotionProviderRequested = false;
	};
	
} // namespace UE::UAF

#undef UE_API