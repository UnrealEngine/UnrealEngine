// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeEditorUtils.h"

#include "CompositeActor.h"
#include "CompositeAnalytics.h"
#include "Layers/CompositeLayerBase.h"
#include "Passes/CompositePassBase.h"
#include "UObject/UObjectGlobals.h"

namespace UE::CompositeEditor::Private
{
	void NotifyCompositeLayersChanged(
		ACompositeActor& CompositeActor, FProperty* CompositeLayersProperty, EPropertyChangeType::Type ChangeType)
	{
		FEditPropertyChain EditChain;
		EditChain.AddTail(CompositeLayersProperty);
		EditChain.SetActivePropertyNode(CompositeLayersProperty);

		FPropertyChangedEvent ChangeEvent(CompositeLayersProperty, ChangeType);
		FPropertyChangedChainEvent ChainEvent(EditChain, ChangeEvent);
		CompositeActor.PostEditChangeChainProperty(ChainEvent);
	}

	TArray<int32> CopyPasses(
		UCompositeLayerBase& DestinationLayer, FProperty* PassListProperty,
		TArray<TObjectPtr<UCompositePassBase>>& DestinationPasses, const TArray<UCompositePassBase*>& SourcePasses, int32 Index)
	{
		TArray<int32> AddedIndices;
		if (SourcePasses.IsEmpty())
		{
			return AddedIndices;
		}

		DestinationLayer.Modify();
		DestinationLayer.PreEditChange(PassListProperty);
		int32 NewIndex = Index == INDEX_NONE ? DestinationPasses.Num() : FMath::Clamp(Index, 0, DestinationPasses.Num());
		for (UCompositePassBase* SourcePass : SourcePasses)
		{
			UCompositePassBase* NewPass = DuplicateObject(SourcePass, &DestinationLayer);
			NewPass->SetFlags(RF_Transactional);
			NewPass->SetDisplayName(MakeUniqueCopiedDisplayName(
				NewPass->GetDisplayName(), MakeArrayView(DestinationPasses), NewPass));
			AddedIndices.Add(DestinationPasses.Insert(NewPass, NewIndex++));
			::Composite::Analytics::RecordPassAdded(*NewPass);
		}

		FPropertyChangedEvent ChangeEvent(PassListProperty, EPropertyChangeType::ArrayAdd);
		DestinationLayer.PostEditChangeProperty(ChangeEvent);
		return AddedIndices;
	}
}
