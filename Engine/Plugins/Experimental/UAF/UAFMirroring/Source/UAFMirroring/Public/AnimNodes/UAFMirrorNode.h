// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "AnimOps/UAFMirrorAnimOp.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"

#include "UAFMirrorNode.generated.h"

class UMirrorDataTable;

#define UE_API UAFMIRRORING_API

namespace UE::UAF
{
	// Anim node shared data to mirror a pose (and related info)
	USTRUCT(DisplayName = "Mirror")
	struct FUAFMirrorNodeDesc : public FUAFModifierAnimNodeDesc
#if CPP
	, public IUAFAnimNodeDescHasAsset
#endif
	{
		GENERATED_BODY()
		
		// SETUP PARAMETERS
		
		// Whether to perform mirror pass
		UPROPERTY(EditAnywhere, Category = Properties, meta=(DisplayName = "Mirror"))
		FBindableBool bShouldMirror = true;

		// Data table to map bones/curves/notifies/markers/etc to their mirrored counterpart
		UPROPERTY(EditAnywhere, Category = Properties)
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
		UPROPERTY(EditAnywhere, Category = Propertiee, meta =(EditCondition = bShouldMirrorPhase))
		float MirroredPhaseOffset = 0.5f;
	
		
		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id) override;
		
		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
	};
	
	// Runtime instance of the mirroring node
	struct FUAFMirrorNode : public FUAFModifierAnimNode, public IUAFAnimNodeTimeline
	{
	public:

		UE_API explicit FUAFMirrorNode(FUAFAnimGraphUpdateContext& Context, const FUAFMirrorNodeDesc& InData);

		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		
		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// IUAFAnimNodeTimeline impl
		UE_API virtual void GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const override;
		UE_API virtual FPhaseValue ComputePhaseVelocity(float DeltaTime) override;
		UE_API virtual void SetTimelineInitParams(const FUAFAnimNodeTimelineInitParams& InitParams) override;
		
#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		
		// Inlined operation for node
		FUAFMirrorAnimOp MirrorAnimOp;
		
		// Instanced node data
		const FUAFMirrorNodeDesc* Data = nullptr;

		FUAFAnimNodeTimelineState TimelineState;
		
		float RestoreTargetPhase = 0;
		bool bSetTargetPhase = false;
	};
	
} // namespace UE::UAF

#undef UE_API