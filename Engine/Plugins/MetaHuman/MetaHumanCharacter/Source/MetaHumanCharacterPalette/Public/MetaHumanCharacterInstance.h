// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterEditorPipeline.h"

#include "HAL/IConsoleManager.h"
#include "MetaHumanParameterMappingTable.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Object.h"

#include "MetaHumanCharacterInstance.generated.h"

struct FMetaHumanPaletteItemKey;
struct FMetaHumanPipelineSlotSelection;
class UMetaHumanCharacterPalette;

UENUM()
enum class EMetaHumanCharacterAssemblyResult : uint8
{
	Succeeded,
	Failed
};

DECLARE_DYNAMIC_DELEGATE_OneParam(FMetaHumanCharacterAssembled, EMetaHumanCharacterAssemblyResult, Result);
DECLARE_DELEGATE_TwoParams(FMetaHumanCharacterAssembledNative, EMetaHumanCharacterAssemblyResult /* Result */, TArray<struct FMetaHumanGeneratedAssetMetadata>&& /* Metadata */);

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMetaHumanCharacterInstanceUpdated);
DECLARE_DYNAMIC_DELEGATE(FMetaHumanCharacterInstanceUpdated_Unicast);
DECLARE_MULTICAST_DELEGATE(FMetaHumanCharacterInstanceUpdatedNative);

/**
 * Used to assemble a renderable character from a Character Palette.
 * 
 * Can be either an asset used in the editor or a transient object generated at runtime.
 */
UCLASS(BlueprintType)
class METAHUMANCHARACTERPALETTE_API UMetaHumanCharacterInstance : public UObject
{
	GENERATED_BODY()

public:
	/** 
	 * Runs the associated Character Pipeline's assembly function to populate the AssemblyOutput. 
	 * 
	 * Fails gracefully if no Character Palette is set.
	 */
	UFUNCTION(BlueprintCallable, Category = CharacterInstance)
	void Assemble(const FMetaHumanCharacterAssembled& OnAssembled);
	void Assemble(const FMetaHumanCharacterAssembledNative& OnAssembledNative = FMetaHumanCharacterAssembledNative());
	void Assemble(const FMetaHumanCharacterAssembled& OnAssembled, const FMetaHumanCharacterAssembledNative& OnAssembledNative);

	/** 
	 * Set the Character Palette that this instance will assemble from.
	 * 
	 * Call with nullptr to clear the existing Palette.
	 */
	UFUNCTION(BlueprintCallable, Category = CharacterInstance)
	void SetCharacterPalette(UMetaHumanCharacterPalette* InCharacterPalette);

	/** May return nullptr */
	TObjectPtr<UMetaHumanCharacterPalette> GetCharacterPalette() const
	{
		return CharacterPalette;
	}

	/** 
	 * Remove any existing selections for this slot and select only the given item.
	 * 
	 * If ItemKey is NAME_None, no item will be selected for this slot.
	 */
	void SetSingleSlotSelection(FName SlotName, const FMetaHumanPaletteItemKey& ItemKey);

	/** 
	 * Get a single item selection for this slot, if there is at least one.
	 * 
	 * If there are multiple selections for this slot, this function returns an arbitrary selection
	 * and repeated calls may return a different selection.
	 */
	[[nodiscard]] bool TryGetAnySlotSelection(FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const;
	[[nodiscard]] static bool TryGetAnySlotSelection(const TArray<FMetaHumanPipelineSlotSelection>& SlotSelections, FName SlotName, FMetaHumanPaletteItemKey& OutItemKey);

	// Begin UObject interface
	virtual void BeginDestroy() override;
	// End UObject interface

	// TODO: The OnInstanceUpdated interface is WIP and will change
	UFUNCTION(BlueprintCallable, Category = CharacterInstance)
	void RegisterOnInstanceUpdated(const FMetaHumanCharacterInstanceUpdated_Unicast& Delegate);

	UFUNCTION(BlueprintCallable, Category = CharacterInstance)
	void UnregisterOnInstanceUpdated(UObject* Object);


	/*
	 * A structure produced by the Character Pipeline that contains the assets belonging to this
	 * instance, such as meshes and materials.
	 *
	 * The type of this struct is guaranteed to be CharacterPalette->GetPipeline()->GetAssemblyOutputStruct()
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = CharacterInstance)
	FInstancedStruct AssemblyOutput;

	/** The parameters to be passed into the Pipeline when this instance is assembled */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CharacterInstance)
	TMap<FName, FMetaHumanParameterValue> InstanceParameters;

	/** 
	 * The selected items for slots on the Pipeline.
	 * 
	 * Palettes have no concept of a default value for a slot, so slots with no selection will not 
	 * select any item for that slot.
	 * 
	 * Some slots allow multiple selections. This is determined by the UMetaHumanCharacterPipelineSpecification.
	 * 
	 * The order of items in this array has no significance. Consider it an unordered set.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CharacterInstance)
	TArray<FMetaHumanPipelineSlotSelection> SlotSelections;

	/** This delegate is mutable so that code that has a const pointer can't change the parameters, but can register for updates */
	mutable FMetaHumanCharacterInstanceUpdatedNative OnInstanceUpdatedNative;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterPalette> CharacterPalette;


	// TODO: Part of the WIP OnInstanceUpdated interface
	void OnConsoleVariablesChanged();
	void OnPaletteBuilt();

	UPROPERTY(Transient, BlueprintAssignable, Category = CharacterInstance)
	FMetaHumanCharacterInstanceUpdated OnInstanceUpdated;

	FConsoleVariableSinkHandle ConsoleVariableSinkHandle;
	bool bIsConsoleVariableSinkRegistered;

	FDelegateHandle OnPaletteBuiltHandle;
};
