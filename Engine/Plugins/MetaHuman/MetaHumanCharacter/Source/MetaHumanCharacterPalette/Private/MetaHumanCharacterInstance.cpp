// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterInstance.h"

#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"

#include "Algo/Find.h"

void UMetaHumanCharacterInstance::Assemble(const FMetaHumanCharacterAssembled& OnAssembled)
{
	Assemble(OnAssembled, FMetaHumanCharacterAssembledNative());
}

void UMetaHumanCharacterInstance::Assemble(const FMetaHumanCharacterAssembledNative& OnAssembledNative)
{
	Assemble(FMetaHumanCharacterAssembled(), OnAssembledNative);
}

void UMetaHumanCharacterInstance::Assemble(
	const FMetaHumanCharacterAssembled& OnAssembled,
	const FMetaHumanCharacterAssembledNative& OnAssembledNative)
{
	if (!Collection
		|| !Collection->GetPipeline())
	{
		OnAssembled.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		OnAssembledNative.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed, TArray<FMetaHumanGeneratedAssetMetadata>());
		return;
	}

	// All selections are propagated to real slots, so the pipeline doesn't have to deal with any
	// virtual slots.
	const TArray<FMetaHumanPipelineSlotSelectionData> RealSlotSelections = Collection->PropagateVirtualSlotSelections(SlotSelections);

	// Not used yet
	const FInstancedStruct AssemblyInput;

	Collection->GetPipeline()->AssembleCollection(
		Collection,
		RealSlotSelections,
		FInstancedStruct(),
		UMetaHumanCollectionPipeline::FOnAssemblyComplete::CreateWeakLambda(
			this,
			[this, OnAssembled, OnAssembledNative](FInstancedStruct&& NewAssemblyOutput, TArray<FMetaHumanGeneratedAssetMetadata>&& Metadata)
			{
				AssemblyOutput = NewAssemblyOutput;

				const EMetaHumanCharacterAssemblyResult Status = AssemblyOutput.IsValid()
					? EMetaHumanCharacterAssemblyResult::Succeeded
					: EMetaHumanCharacterAssemblyResult::Failed;

				OnAssembled.ExecuteIfBound(Status);
				OnAssembledNative.ExecuteIfBound(Status, MoveTemp(Metadata));

				if (Status == EMetaHumanCharacterAssemblyResult::Succeeded)
				{
					OnInstanceUpdated.Broadcast();
					OnInstanceUpdatedNative.Broadcast();
				}
			}));
}

void UMetaHumanCharacterInstance::SetMetaHumanCollection(UMetaHumanCollection* InCharacterPalette)
{
	if (Collection
		&& OnPaletteBuiltHandle.IsValid())
	{
		Collection->OnPaletteBuilt.Remove(OnPaletteBuiltHandle);
		OnPaletteBuiltHandle.Reset();
	}

	Collection = InCharacterPalette;

	// Ensure we don't keep stale assembly output from a different character.
	//
	// This allows code to safely assume that any Instance belonging to a Character Palette contains
	// assembly output compatible with that Character Palette.
	AssemblyOutput.Reset();

	if (!Collection)
	{
		return;
	}

	OnPaletteBuiltHandle = Collection->OnPaletteBuilt.AddUObject(this, &UMetaHumanCharacterInstance::OnPaletteBuilt);
}

void UMetaHumanCharacterInstance::SetSingleSlotSelection(FName SlotName, const FMetaHumanPaletteItemKey& ItemKey)
{
	SetSingleSlotSelection(FMetaHumanPaletteItemPath(), SlotName, ItemKey);
}

void UMetaHumanCharacterInstance::SetSingleSlotSelection(const FMetaHumanPaletteItemPath& ParentItemPath, FName SlotName, const FMetaHumanPaletteItemKey& ItemKey)
{
	// This is not the most efficient implementation, but it is very simple and this is not a 
	// performance critical function.

	// Remove all existing entries for this slot
	SlotSelections.RemoveAllSwap([&ParentItemPath, SlotName](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection.ParentItemPath == ParentItemPath
				&& Element.Selection.SlotName == SlotName;
		});

	if (!ItemKey.IsNull())
	{
		// Add a new entry at the end
		SlotSelections.Emplace(FMetaHumanPipelineSlotSelectionData(FMetaHumanPipelineSlotSelection(ParentItemPath, SlotName, ItemKey)));
	}
}

bool UMetaHumanCharacterInstance::TryAddSlotSelection(const FMetaHumanPipelineSlotSelection& Selection)
{
	// TODO: Validation

	FMetaHumanPipelineSlotSelectionData NewSelectionData;
	NewSelectionData.Selection = Selection;

	SlotSelections.Add(NewSelectionData);

	return true;
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const
{
	return TryGetAnySlotSelection(SlotSelections, FMetaHumanPaletteItemPath(), SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(const FMetaHumanPaletteItemPath& ParentItemPath, FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const
{
	return TryGetAnySlotSelection(SlotSelections, ParentItemPath, SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections, 
	FName SlotName, 
	FMetaHumanPaletteItemKey& OutItemKey)
{
	return TryGetAnySlotSelection(SlotSelections, FMetaHumanPaletteItemPath(), SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections, 
	const FMetaHumanPaletteItemPath& ParentItemPath, 
	FName SlotName, 
	FMetaHumanPaletteItemKey& OutItemKey)
{
	const FMetaHumanPipelineSlotSelectionData* Selection = Algo::FindByPredicate(SlotSelections,
		[&ParentItemPath, SlotName](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection.ParentItemPath == ParentItemPath
				&& Element.Selection.SlotName == SlotName;
		});

	if (!Selection)
	{
		// Initialize this to the null item in case the caller tries to read it
		OutItemKey = FMetaHumanPaletteItemKey();
		return false;
	}

	OutItemKey = Selection->Selection.SelectedItem;
	return true;
}

bool UMetaHumanCharacterInstance::ContainsSlotSelection(const FMetaHumanPipelineSlotSelection& Selection) const
{
	return SlotSelections.ContainsByPredicate(
		[&Selection](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection == Selection;
		});
}

bool UMetaHumanCharacterInstance::TryRemoveSlotSelection(const FMetaHumanPipelineSlotSelection& Selection)
{
	const int32 Index = SlotSelections.IndexOfByPredicate(
		[&Selection](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection == Selection;
		});

	if (Index == INDEX_NONE)
	{
		return false;
	}

	SlotSelections.RemoveAtSwap(Index);
	return true;
}

const TArray<FMetaHumanPipelineSlotSelectionData>& UMetaHumanCharacterInstance::GetSlotSelectionData() const
{
	return SlotSelections;
}

void UMetaHumanCharacterInstance::RegisterOnInstanceUpdated(const FMetaHumanCharacterInstanceUpdated_Unicast& Delegate)
{
	if (!bIsConsoleVariableSinkRegistered)
	{
		ConsoleVariableSinkHandle = IConsoleManager::Get().RegisterConsoleVariableSink_Handle(
			FConsoleCommandDelegate::CreateUObject(this, &UMetaHumanCharacterInstance::OnConsoleVariablesChanged));

		bIsConsoleVariableSinkRegistered = true;
	}

	OnInstanceUpdated.Add(Delegate);
}

void UMetaHumanCharacterInstance::UnregisterOnInstanceUpdated(UObject* Object)
{
	OnInstanceUpdated.RemoveAll(Object);

	if (!OnInstanceUpdated.IsBound()
		&& bIsConsoleVariableSinkRegistered)
	{
		IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(ConsoleVariableSinkHandle);
		bIsConsoleVariableSinkRegistered = false;
	}
}

void UMetaHumanCharacterInstance::BeginDestroy()
{
	Super::BeginDestroy();

	if (bIsConsoleVariableSinkRegistered)
	{
		IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(ConsoleVariableSinkHandle);
		bIsConsoleVariableSinkRegistered = false;
	}

	if (OnPaletteBuiltHandle.IsValid())
	{
		// If the handle is valid, Collection shouldn't be null, but this can happen if the
		// asset referenced by Collection is forcibly deleted in the editor.
		if (Collection)
		{
			Collection->OnPaletteBuilt.Remove(OnPaletteBuiltHandle);
		}
		OnPaletteBuiltHandle.Reset();
	}
}

void UMetaHumanCharacterInstance::OnConsoleVariablesChanged()
{
	// TODO: Only re-assemble if any cvars that affect the Parameter Mapping Table have changed
	if (Collection)
	{
		Assemble();
	}
}

void UMetaHumanCharacterInstance::OnPaletteBuilt()
{
	check(Collection);
	check(OnPaletteBuiltHandle.IsValid());

	Assemble();
}
