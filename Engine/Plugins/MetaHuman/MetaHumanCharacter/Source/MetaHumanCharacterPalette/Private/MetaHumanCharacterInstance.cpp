// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterInstance.h"

#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterEditorPipeline.h"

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
	if (!CharacterPalette
		|| !CharacterPalette->GetPipeline())
	{
		OnAssembled.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		OnAssembledNative.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed, TArray<FMetaHumanGeneratedAssetMetadata>());
		return;
	}

	CharacterPalette->GetPipeline()->AssembleCharacterInstance(
		this,
		UMetaHumanCharacterPipeline::FOnAssemblyComplete::CreateWeakLambda(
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

void UMetaHumanCharacterInstance::SetCharacterPalette(UMetaHumanCharacterPalette* InCharacterPalette)
{
	if (CharacterPalette
		&& OnPaletteBuiltHandle.IsValid())
	{
		CharacterPalette->OnPaletteBuilt.Remove(OnPaletteBuiltHandle);
		OnPaletteBuiltHandle.Reset();
	}

	CharacterPalette = InCharacterPalette;

	// Ensure we don't keep stale assembly output from a different character.
	//
	// This allows code to safely assume that any Instance belonging to a Character Palette contains
	// assembly output compatible with that Character Palette.
	AssemblyOutput.Reset();

	if (!CharacterPalette)
	{
		return;
	}

	OnPaletteBuiltHandle = CharacterPalette->OnPaletteBuilt.AddUObject(this, &UMetaHumanCharacterInstance::OnPaletteBuilt);
}

void UMetaHumanCharacterInstance::SetSingleSlotSelection(FName SlotName, const FMetaHumanPaletteItemKey& ItemKey)
{
	// This is not the most efficient implementation, but it is very simple and this is not a 
	// performance critical function.

	// Remove all existing entries for this slot
	SlotSelections.RemoveAllSwap([SlotName](const FMetaHumanPipelineSlotSelection& Element)
		{
			return Element.SlotName == SlotName;
		});

	if (ItemKey.IsValid())
	{
		// Add a new entry at the end
		SlotSelections.Emplace(SlotName, ItemKey);
	}
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const
{
	return TryGetAnySlotSelection(SlotSelections, SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(const TArray<FMetaHumanPipelineSlotSelection>& SlotSelections, FName SlotName, FMetaHumanPaletteItemKey& OutItemKey)
{
	const FMetaHumanPipelineSlotSelection* Selection = Algo::FindBy(SlotSelections, SlotName, &FMetaHumanPipelineSlotSelection::SlotName);

	if (!Selection)
	{
		// Initialize this to the null item in case the caller tries to read it
		OutItemKey = FMetaHumanPaletteItemKey();
		return false;
	}

	OutItemKey = Selection->ItemKey;
	return true;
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
		// If the handle is valid, CharacterPalette shouldn't be null, but this can happen if the
		// asset referenced by CharacterPalette is forcibly deleted in the editor.
		if (CharacterPalette)
		{
			CharacterPalette->OnPaletteBuilt.Remove(OnPaletteBuiltHandle);
		}
		OnPaletteBuiltHandle.Reset();
	}
}

void UMetaHumanCharacterInstance::OnConsoleVariablesChanged()
{
	// TODO: Only re-assemble if any cvars that affect the Parameter Mapping Table have changed
	if (CharacterPalette)
	{
		Assemble();
	}
}

void UMetaHumanCharacterInstance::OnPaletteBuilt()
{
	check(CharacterPalette);
	check(OnPaletteBuiltHandle.IsValid());

	Assemble();
}
