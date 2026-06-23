// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFAnimNodeMontageTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimOps/UAFDecompressAnimSequenceAnimOp.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	struct IUAFMontageSlotContainerNode;

	// Anim Node to decompress and play the animation sequences within montages
	// Different from the regular SequencerPlayerNode since how much the animation advances each frame
	// is provided externally by the Montage Advance instead of handled internally to the anim node.
	class FUAFMontagePlayerNode : public FUAFAnimNode, public IUAFMontageDataNode
	{
	public:
		UE_API explicit FUAFMontagePlayerNode(FUAFAnimGraphUpdateContext& Context, const int32 InMontageInstanceID, const FName& InMontageName);
		
		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
		// IUAFMontageDataNode impl
		virtual int32 GetMontageInstanceID() const override;
		
#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
	
	private:
		int32 MontageInstanceID = INDEX_NONE;
		FName MontageName = NAME_None;
		IUAFMontageSlotContainerNode* CachedMontageSlotContainer = nullptr;
		FUAFDecompressAnimSequenceAnimOp DecompressAnimOp;
	};
}

#undef UE_API
