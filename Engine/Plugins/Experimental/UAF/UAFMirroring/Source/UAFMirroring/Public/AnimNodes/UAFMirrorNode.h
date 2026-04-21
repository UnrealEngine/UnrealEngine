// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeData.h"
#include "UAF/AnimNodes/IUAFAnimNodeDataHasAsset.h"
#include "AnimOps/UAFMirrorAnimOp.h"

#include "UAFMirrorNode.generated.h"

class UMirrorDataTable;

#define UE_API UAFMIRRORING_API

namespace UE::UAF
{
	// Anim node shared data to mirror a pose (and related info)
	USTRUCT(DisplayName = "Mirror")
	struct FUAFMirrorNodeData : public FUAFModifierAnimNodeData
#if CPP
	, public IUAFAnimNodeDataHasAsset
#endif
	{
		GENERATED_BODY()
		
		// SETUP PARAMETERS
		
		// Whether to perform mirror pass
		UPROPERTY(EditAnywhere, Category = Settings, meta=(DisplayName = "Mirror"))
		FBindableBool bShouldMirror = true;

		// Data table to map bones/curves/notifies/markers/etc to their mirrored counterpart
		UPROPERTY(EditAnywhere, Category = Settings)
		TObjectPtr<UMirrorDataTable> MirrorDataTable = nullptr;
		
		// FILTER PARAMETERS

		// Whether to mirror bone transforms
		UPROPERTY(EditAnywhere, Category = Channels, meta=(DisplayName = "Bones"))
		bool bShouldMirrorBones = true;

		// Whether to mirror animation curves
		UPROPERTY(EditAnywhere, Category = Channels, meta=(DisplayName = "Curves"))
		bool bShouldMirrorCurves = true;

		// Whether to mirror attributes
		UPROPERTY(EditAnywhere, Category = Channels, meta=(DisplayName = "Attributes"))
		bool bShouldMirrorAttributes = true;
		
		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDataInterfaceId Id) override;
		
		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
	};
	
	// Runtime instance of the mirroring node
	struct FUAFMirrorNode : public FUAFModifierAnimNode
	{
	public:

		UE_API explicit FUAFMirrorNode(FUAFAnimGraphUpdateContext& GraphContext, const FUAFMirrorNodeData& InData);
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		
		// Inlined operation for node
		FUAFMirrorAnimOp MirrorAnimOp;
		
		// Instanced node data
		const FUAFMirrorNodeData* Data = nullptr;
	};
	
} // namespace UE::UAF

#undef UE_API