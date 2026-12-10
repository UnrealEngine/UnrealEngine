// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "VerseMaterialSlotLibrary.generated.h"

/**
 * Editor scripting for Verse material slots (material-typed properties, such as the slots of a mesh_component), covering
 * what the slot's details panel row does:  assigning a material, Enable Parameters, resetting parameters, and editing
 * parameter values.  Each edit is a single undoable transaction, and records prefab instance overrides the same way the
 * details panel does.
 *
 * Slots are named by their Verse field name (e.g. "WorldGridMaterial" for /Engine/BasicShapes/Cube), and parameters by
 * their displayed name, without any interface qualifier.  An unknown slot, or one that isn't material-typed, raises a
 * script error.
 *
 * From Python:  unreal.VerseMaterialSlotLibrary.enable_slot_parameters(component, "WorldGridMaterial")
 */
UCLASS(MinimalAPI)
class UVerseMaterialSlotLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The Verse names of the object's material slots. */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static TArray<FName> GetMaterialSlotNames(UObject* Owner);

	/** The object path of the material the slot points at, or empty if unset. */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static FString GetSlotMaterial(UObject* Owner, FName SlotName);

	/** The class of the slot's Verse material wrapper:  the base material class, or the material's reflected class when parameters are enabled. */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static UClass* GetSlotWrapperClass(UObject* Owner, FName SlotName);

	/**
	 * Assigns a material to the slot, the same as picking it in the slot's asset picker.  With bPreserveMatchingParameters,
	 * a slot with parameters enabled keeps them when the new material shares any parameter (by name and type), carrying
	 * those values over;  otherwise the slot ends up with parameters disabled.
	 *
	 * @return True if the material was assigned.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool SetSlotMaterial(UObject* Owner, FName SlotName, const FString& MaterialPath, bool bPreserveMatchingParameters = true);

	/** True if the slot has parameters enabled, i.e. its details panel row shows inline parameters. */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool HasEnabledSlotParameters(UObject* Owner, FName SlotName);

	/**
	 * True if the slot's Enable Parameters button would be offered and enabled:  parameters aren't enabled yet, and the
	 * material has a reflected class with parameters.  False also when the material still needs a Verse compile.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool CanEnableSlotParameters(UObject* Owner, FName SlotName);

	/** Same as the Enable Parameters button.  Returns false without changing anything if CanEnableSlotParameters is false. */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool EnableSlotParameters(UObject* Owner, FName SlotName);

	/**
	 * Same as resetting the slot's Material Parameters group:  disables parameters, discarding their values.  Returns false
	 * without changing anything if the slot has no parameters enabled.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool ResetSlotParameters(UObject* Owner, FName SlotName);

	/** The names of the slot's enabled parameters, empty if parameters aren't enabled. */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static TArray<FName> GetSlotParameterNames(UObject* Owner, FName SlotName);

	/**
	 * Reads a parameter's value as property text, e.g. "0.500000" for a float, to OutValue.
	 *
	 * @return true if the slot has the parameter enabled and the text imported.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool GetSlotParameterValue(UObject* Owner, FName SlotName, FName ParameterName, FString& OutValue);

	/**
	 * Writes a parameter's value from property text, in the format GetSlotParameterValue produces.  The value is pushed to
	 * the slot's material instance immediately.
	 *
	 * @return true if the slot has the parameter enabled and the text imported.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool SetSlotParameterValue(UObject* Owner, FName SlotName, FName ParameterName, const FString& Value);

	/**
	 * Reads a Verse `color` or `color_alpha` parameter, with alpha 1 for a `color`, to OutValue.  Use this rather than
	 * GetSlotParameterValue for colors, whose property text has mangled field names.
	 *
	 * @return true if the slot has the color parameter enabled.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool GetSlotColorParameterValue(UObject* Owner, FName SlotName, FName ParameterName, FLinearColor& OutValue);

	/**
	 * Writes a Verse `color` or `color_alpha` parameter (alpha ignored for a `color`).  The value is pushed to the slot's
	 * material instance immediately.
	 *
	 * @return true if the slot has the color parameter enabled.
	 */
	UFUNCTION(BlueprintCallable, Category = "Verse|Material Slots")
	static bool SetSlotColorParameterValue(UObject* Owner, FName SlotName, FName ParameterName, const FLinearColor& Value);
};
