// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanPipelineSlotSelection.h"
#include "MetaHumanPipelineSlotSelectionData.h"

#include "HAL/IConsoleManager.h"
#include "MetaHumanParameterMappingTable.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Object.h"

#include "MetaHumanCharacterInstance.generated.h"

struct FMetaHumanPaletteItemKey;
struct FMetaHumanPipelineSlotSelection;
class UMetaHumanCollection;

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
 * Used to assemble a renderable character from a MetaHuman Collection.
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
	 * Fails gracefully if no MetaHuman Collection is set.
	 */
	UFUNCTION(BlueprintCallable, Category = CharacterInstance)
	void Assemble(const FMetaHumanCharacterAssembled& OnAssembled);
	void Assemble(const FMetaHumanCharacterAssembledNative& OnAssembledNative = FMetaHumanCharacterAssembledNative());
	void Assemble(const FMetaHumanCharacterAssembled& OnAssembled, const FMetaHumanCharacterAssembledNative& OnAssembledNative);

	/** 
	 * Set the MetaHuman Collection that this instance will assemble from.
	 * 
	 * Call with nullptr to clear the existing Collection.
	 */
	UFUNCTION(BlueprintCallable, Category = CharacterInstance)
	void SetMetaHumanCollection(UMetaHumanCollection* InCollection);

	/** May return nullptr */
	TObjectPtr<UMetaHumanCollection> GetMetaHumanCollection() const
	{
		return Collection;
	}

	/** 
	 * Remove any existing selections for this slot and select only the given item.
	 * 
	 * If ItemKey is NAME_None, no item will be selected for this slot.
	 */
	void SetSingleSlotSelection(FName SlotName, const FMetaHumanPaletteItemKey& ItemKey);
	void SetSingleSlotSelection(const FMetaHumanPaletteItemPath& ParentItemPath, FName SlotName, const FMetaHumanPaletteItemKey& ItemKey);

	// Adds the provided slot selection if valid, e.g. won't allow duplicate selections or multiple selections for slots that don't allow it
	[[nodiscard]] bool TryAddSlotSelection(const FMetaHumanPipelineSlotSelection& Selection);

	/** 
	 * Get a single item selection for this slot, if there is at least one.
	 * 
	 * If there are multiple selections for this slot, this function returns an arbitrary selection
	 * and repeated calls may return a different selection.
	 */
	[[nodiscard]] bool TryGetAnySlotSelection(FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const;
	[[nodiscard]] bool TryGetAnySlotSelection(const FMetaHumanPaletteItemPath& ParentItemPath, FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const;

	[[nodiscard]] static bool TryGetAnySlotSelection(
		const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections, 
		FName SlotName, 
		FMetaHumanPaletteItemKey& OutItemKey);

	[[nodiscard]] static bool TryGetAnySlotSelection(
		const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections, 
		const FMetaHumanPaletteItemPath& ParentItemPath, 
		FName SlotName, 
		FMetaHumanPaletteItemKey& OutItemKey);

	bool ContainsSlotSelection(const FMetaHumanPipelineSlotSelection& Selection) const;
	// Returns true if the selection existed and was removed, false if it didn't exist
	bool TryRemoveSlotSelection(const FMetaHumanPipelineSlotSelection& Selection);

	const TArray<FMetaHumanPipelineSlotSelectionData>& GetSlotSelectionData() const;

	//
	// TODO: Instance Parameter API
	//
	// As part of the assembly process, the pipeline will output a set of Instance Parameters that 
	// are possible to set on this assembled Instance. This allows us to implement things like 
	// material parameters on clothing.
	//
	// There will be a function on this class to retrieve the list of settable Instance Parameters.
	//
	// Each Instance Parameter will have:
	// * An item path to say which item it belongs to (the empty item path will signify that it belongs to the Collection)
	// * The FName internal name of the parameter
	// * The FText display name of the parameter
	// * The type of the parameter, e.g. float, UTexture2D (need to work out the best way to represent this; could try to use the FPropertyBag type system)
	// * The acceptable range of values, to allow e.g. a slider to be shown in the UI
	// * Any other UI metadata that may be needed, such as category name
	//
	// There will also be functions to get and set the value of Instance Parameters. The values 
	// that are set via these functions will persist on the Instance, so that, for example, the 
	// user could edit an Instance saved as an asset on disk to give the character blue hair, and
	// then that parameter value will be applied whenever the character is assembled. 
	//
	// If the Instance is already assembled, the values should both be applied to the assembly 
	// output AND stored in a way that will persist. The values could be stored in the same data
	// structure as the slot selections or a different data structure.
	//
	// Setting Instance Parameters via this API after the Instance is assembled will necessarily 
	// modify the assembly output. However, we don't want users to have to reconstruct the whole
	// character actor unnecessarily, so triggering OnInstanceUpdated is probably not the best 
	// approach.
	//
	// We could specify that changing an Instance Parameter must not require any notification, i.e.
	// it can't change anything that any other code would need to know about, but this may be 
	// overly restrictive. On the other hand, adding an OnInstanceParameterUpdated wouldn't be that
	// helpful, as users registering for this callback would have no way of knowing what they need
	// to do, e.g. should they mark one of the components' render state dirty? Which one?
	//
	// Setting a parameter on a UMaterialInstanceDynamic shouldn't need anything else to be 
	// notified, so we could defer implementing a notification mechanism until we have a use case.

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
	 * The type of this struct is guaranteed to be Collection->GetPipeline()->GetSpecification()->AssemblyOutputStruct
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = CharacterInstance)
	FInstancedStruct AssemblyOutput;

	// If non-null, this overrides the runtime pipeline on the Collection
	//
	// Must be the same class as the Collection's runtime pipeline, or a subclass of it
	UPROPERTY(EditAnywhere, Category = CharacterInstance)
	TObjectPtr<UMetaHumanCollectionPipeline> OverridePipelineInstance;

	/** This delegate is mutable so that code that has a const pointer can't change the parameters, but can register for updates */
	mutable FMetaHumanCharacterInstanceUpdatedNative OnInstanceUpdatedNative;

private:
	/** 
	 * The selected items for slots on the Pipeline.
	 * 
	 * Slots with no selection will select the default item for the slot.
	 * 
	 * Some slots allow multiple selections. This is determined by the UMetaHumanCharacterPipelineSpecification.
	 * 
	 * The order of items in this array has no significance. Consider it an unordered set.
	 */
	UPROPERTY(VisibleAnywhere, Category = CharacterInstance)
	TArray<FMetaHumanPipelineSlotSelectionData> SlotSelections;

	UPROPERTY()
	TObjectPtr<UMetaHumanCollection> Collection;


	// TODO: Part of the WIP OnInstanceUpdated interface
	void OnConsoleVariablesChanged();
	void OnPaletteBuilt();

	UPROPERTY(Transient, BlueprintAssignable, Category = CharacterInstance)
	FMetaHumanCharacterInstanceUpdated OnInstanceUpdated;

	FConsoleVariableSinkHandle ConsoleVariableSinkHandle;
	bool bIsConsoleVariableSinkRegistered;

	FDelegateHandle OnPaletteBuiltHandle;
};
