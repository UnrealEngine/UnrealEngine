// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IUAFAnimNodeDescHasAsset.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

#include "UAFAnimTreeNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class UUAFAnimTree;
	
	// Anim Node which references an AnimTree asset and creates the Anim Node from that asset
	USTRUCT(DisplayName = "Anim Tree")
	struct FUAFAnimTreeNodeDesc : public FUAFAnimNodeDesc
#if CPP
, public IUAFAnimNodeDescHasAsset
#endif
	{
		GENERATED_BODY()

		UE_API FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;

		// Edited via the FUAFAnimNodeDescEx asset selector, which hides this property in-place
		// (see GetAssetPropertyName).
		UPROPERTY(EditAnywhere, Category = Properties)
		TObjectPtr<UUAFAnimTree> AnimTree;

		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack) override;

		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
		UE_API virtual FName GetAssetPropertyName() const override;
	};

	class FUAFAnimTreeNode : public FUAFAnimNode
	{
	public:
		UE_API FUAFAnimTreeNode(FUAFAnimGraphUpdateContext& Context, const UUAFAnimTree*  InAsset);

		static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

#if UAF_TRACE_ENABLED || WITH_EDITOR
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
#endif
		
#if UAF_TRACE_ENABLED
		virtual FString GetDebugName() const override;
		virtual UStruct* GetDebugStruct() const override;
#endif
	
	protected:
		TObjectPtr<const UUAFAnimTree> Asset;
			
#if WITH_EDITOR
		int32 CompileCounter = 0;
#endif
	};
}

#undef UE_API
