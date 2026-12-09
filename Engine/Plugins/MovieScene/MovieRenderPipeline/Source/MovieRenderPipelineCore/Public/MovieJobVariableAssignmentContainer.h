// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Graph/MovieGraphCommon.h"
#include "Graph/MovieGraphValueContainer.h"	// For GetOptionalValue()
#include "StructUtils/PropertyBag.h"

#include "MovieJobVariableAssignmentContainer.generated.h"

#define UE_API MOVIERENDERPIPELINECORE_API

class UMovieGraphConfig;
class UMovieGraphVariable;

namespace UE::MovieGraph::Private
{
	struct FVariableAssignmentContainerAccess;
}

/**
 * Holds a group of properties which override variable values on the job's associated graph (if any). Overrides are not
 * added manually. Instead, UpdateGraphVariableOverrides() should be called which will update, add, or remove overrides
 * as appropriate. After the update, overrides can have their values retrieved and set. Graph variables with Expose as Override
 * disabled (see UMovieGraphVariable::SetExposeAsOverride()) never get an override.
 *
 * Each override has an enable state that is separate from its value. Setting a value (SetValueBool(), SetValueInt32(),
 * SetValueSerializedString(), etc.) does not enable the override; it is ignored during evaluation until
 * SetVariableAssignmentEnableState(Variable, true) is called.
 *
 * While an override is disabled, the variable evaluates to its inherited value (see GetInheritedValueSerializedString()): for a
 * shot's assignments, the value of the next enabled override that evaluation checks, else the graph variable's default. In the editor, refreshing the assignments (eg, UMoviePipelineExecutorJob::GetGraphVariableAssignments()) copies the inherited
 * value into disabled overrides, so they show the value that will be used and enabling one starts from that value. A disabled
 * override whose value was changed (eg, by a script, or by editing it and then disabling it) keeps its value instead.
 */
UCLASS(MinimalAPI, BlueprintType)
class UMovieJobVariableAssignmentContainer : public UObject
{
	GENERATED_BODY()

public:
	UMovieJobVariableAssignmentContainer() = default;

	//~ Begin UObject interface
	UE_API virtual void PostLoad() override;
	//~ End UObject interface

	/**
	 * Sets the graph config associated with the variable assignments.
	 */
	UFUNCTION(BlueprintCallable, Category="Graph")
	UE_API void SetGraphConfig(const TSoftObjectPtr<UMovieGraphConfig>& InGraphConfig);

	/** Gets the graph that is associated with this container. */
	UFUNCTION(BlueprintCallable, Category="Graph")
	UE_API TSoftObjectPtr<UMovieGraphConfig> GetGraphConfig() const;

	/** Gets the number of variable assignments present in this container. Assignments that are disabled are counted. */
	UE_API uint32 GetNumAssignments() const;

	/**
	 * Gets the property bag struct that holds the assignments, or nullptr if there are none. After UpdateGraphVariableOverrides(), containers
	 * for the same graph (updated with the same bExcludeJobOnlyVariables) share the same struct, which lets them be edited together.
	 */
	UE_API const UPropertyBag* GetPropertyBagStruct() const;

	/** Gets the bool value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueBool(const UMovieGraphVariable* InGraphVariable, bool& bOutValue) const;

	/** Gets the byte value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueByte(const UMovieGraphVariable* InGraphVariable, uint8& OutValue) const;

	/** Gets the int32 value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueInt32(const UMovieGraphVariable* InGraphVariable, int32& OutValue) const;

	/** Gets the int64 value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueInt64(const UMovieGraphVariable* InGraphVariable, int64& OutValue) const;

	/** Gets the float value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueFloat(const UMovieGraphVariable* InGraphVariable, float& OutValue) const;

	/** Gets the double value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueDouble(const UMovieGraphVariable* InGraphVariable, double& OutValue) const;

	/** Gets the FName value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueName(const UMovieGraphVariable* InGraphVariable, FName& OutValue) const;

	/** Gets the FString value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueString(const UMovieGraphVariable* InGraphVariable, FString& OutValue) const;

	/** Gets the FText value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueText(const UMovieGraphVariable* InGraphVariable, FText& OutValue) const;

	/** Gets the enum value (for a specific enum) of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueEnum(const UMovieGraphVariable* InGraphVariable, uint8& OutValue, const UEnum* RequestedEnum = nullptr) const;

	/** Gets the struct value (for a specific struct) of the specified property. Returns true on success, else false. */
	UE_API bool GetValueStruct(const UMovieGraphVariable* InGraphVariable, FStructView& OutValue, const UScriptStruct* RequestedStruct = nullptr) const;

	/** Gets the object value (for a specific class) of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueObject(const UMovieGraphVariable* InGraphVariable, UObject*& OutValue, const UClass* RequestedClass = nullptr) const;

	/** Gets the UClass value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool GetValueClass(const UMovieGraphVariable* InGraphVariable, UClass*& OutValue) const;

	/** Gets the serialized string value of the specified property. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API FString GetValueSerializedString(const UMovieGraphVariable* InGraphVariable);

	/** Gets the enum value of the specified property. Returns true on success, else false. */
	template <typename T>
	bool GetValueEnum(const UMovieGraphVariable* InGraphVariable, T& OutValue) const
	{
		TValueOrError<T, EPropertyBagResult> Result = Value.GetValueEnum<T>(ConvertVariableToInternalName(InGraphVariable));
		return UE::MovieGraph::Private::GetOptionalValue<T>(Result, OutValue);
	}

	/** Gets the struct value of the specified property. Returns true on success, else false. */
	template <typename T>
	bool GetValueStruct(const UMovieGraphVariable* InGraphVariable, T*& OutValue) const
	{
		TValueOrError<T*, EPropertyBagResult> Result = Value.GetValueStruct<T*>(ConvertVariableToInternalName(InGraphVariable));
		return UE::MovieGraph::Private::GetOptionalValue<T*>(Result, OutValue);
	}

	/** Gets the object value of the specified property. Returns true on success, else false. */
	template <typename T>
	bool GetValueObject(const UMovieGraphVariable* InGraphVariable, T*& OutValue) const
	{
		TValueOrError<T*, EPropertyBagResult> Result = Value.GetValueObject<T*>(ConvertVariableToInternalName(InGraphVariable));
		return UE::MovieGraph::Private::GetOptionalValue<T*>(Result, OutValue);
	}

	/** Sets the bool value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueBool(const UMovieGraphVariable* InGraphVariable, const bool bInValue);

	/** Sets the byte value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueByte(const UMovieGraphVariable* InGraphVariable, const uint8 InValue);

	/** Sets the int32 value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueInt32(const UMovieGraphVariable* InGraphVariable, const int32 InValue);

	/** Sets the int64 value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueInt64(const UMovieGraphVariable* InGraphVariable, const int64 InValue);

	/** Sets the float value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueFloat(const UMovieGraphVariable* InGraphVariable, const float InValue);

	/** Sets the double value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueDouble(const UMovieGraphVariable* InGraphVariable, const double InValue);

	/** Sets the FName value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueName(const UMovieGraphVariable* InGraphVariable, const FName InValue);

	/** Sets the FString value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueString(const UMovieGraphVariable* InGraphVariable, const FString& InValue);

	/** Sets the FText value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueText(const UMovieGraphVariable* InGraphVariable, const FText& InValue);

	/** Sets the enum value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueEnum(const UMovieGraphVariable* InGraphVariable, const uint8 InValue, const UEnum* Enum);

	/** Sets the struct value of the specified property. Returns true on success, else false. */
	UE_API bool SetValueStruct(const UMovieGraphVariable* InGraphVariable, FConstStructView InValue);

	/** Sets the object value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueObject(const UMovieGraphVariable* InGraphVariable, UObject* InValue);

	/** Sets the class value of the specified property. Returns true on success, else false. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueClass(const UMovieGraphVariable* InGraphVariable, UClass* InValue);

	/** Sets the serialized value of this member. The string should be the serialized representation of the value. Returns true on success, else false.*/
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API bool SetValueSerializedString(const UMovieGraphVariable* InGraphVariable, const FString& NewValue);

	/** Sets the enum value of the specified property. Returns true on success, else false. */
	template <typename T>
	bool SetValueEnum(const UMovieGraphVariable* InGraphVariable, const T InValue)
	{
		return Value.SetValueEnum<T>(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
	}

	/** Sets the struct value of the specified property. Returns true on success, else false. */
	template <typename T>
	bool SetValueStruct(const UMovieGraphVariable* InGraphVariable, const T& InValue)
	{
		return Value.SetValueStruct<T>(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
	}

	/** Sets the object value of the specified property. Returns true on success, else false. */
	template <typename T>
	bool SetValueObject(const UMovieGraphVariable* InGraphVariable, T* InValue)
	{
		return Value.SetValueObject<T>(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
	}

	/** Gets the type of the value stored in the specified property. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API EMovieGraphValueType GetValueType(const UMovieGraphVariable* InGraphVariable) const;

	/** Gets the object that defines the enum, struct, or class stored in the specified property. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API const UObject* GetValueTypeObject(const UMovieGraphVariable* InGraphVariable) const;

	/** Gets the container type of the stored value in the specified property. */
	UFUNCTION(BlueprintCallable, Category="Value")
	UE_API EMovieGraphContainerType GetValueContainerType(const UMovieGraphVariable* InGraphVariable) const;

	/**
	 * Gets a value container object rather than a strongly-typed value. Useful if the type of the value is not known
	 * ahead of time. If no property for the specified variable exists, OutValueContainer will not be modified.
	 */
	UE_API bool GetValueContainer(const UMovieGraphVariable* InGraphVariable, TObjectPtr<UMovieGraphValueContainer>& OutValueContainer);

	/**
	 * Updates an existing variable assignment for the provided graph variable to a new enable state. An override only
	 * affects evaluation while it is enabled. Does not add an assignment; returns false if no assignment exists for the
	 * variable (see UpdateGraphVariableOverrides()), else returns true on success.
	 */
	UFUNCTION(BlueprintCallable, Category = "Graph")
	UE_API bool SetVariableAssignmentEnableState(const UMovieGraphVariable* InGraphVariable, bool bIsEnabled);

	/**
	 * Gets the enable state of the variable assignment for the provided graph variable. The enable state is provided
	 * via bOutIsEnabled. Returns true if an enable state was set on the variable and bOutIsEnabled was changed, else false.
	 */
	UFUNCTION(BlueprintCallable, Category = "Graph")
	UE_API bool GetVariableAssignmentEnableState(const UMovieGraphVariable* InGraphVariable, bool& bOutIsEnabled);

	/**
	 * Gets the serialized value that the assignment for the provided graph variable inherits, ie, the value the variable evaluates to
	 * while this assignment's override is disabled. For a shot's assignments, evaluation uses the first enabled override in this order:
	 * the shot's assignments for its own graph, the shot's override of the primary (job) graph (skipped for variables restricted to the
	 * job level), then the job's assignments; a shot's assignments inherit the value of the first enabled override after them in that
	 * order. Otherwise (and for all other assignments), the graph variable's default value is inherited. Returns an empty string if this
	 * container has no assignment for the variable.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Value")
	UE_API FString GetInheritedValueSerializedString(const UMovieGraphVariable* InGraphVariable) const;

	/**
	 * Sets the value of the assignment for the provided graph variable to its inherited value (see GetInheritedValueSerializedString()).
	 * The enable state of the assignment is not changed. Returns true on success, else false.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Value")
	UE_API bool ResetValueToInherited(const UMovieGraphVariable* InGraphVariable);

#if WITH_EDITOR
	/**
	 * Gets the graph variable whose assignment is stored in the property named InPropertyName (the name of a property in this
	 * container's property bag), or nullptr if the property does not hold an assignment for a variable in the associated graph. Also
	 * returns nullptr if the variable was renamed since the assignments were last updated (see UpdateGraphVariableOverrides()).
	 */
	UE_API const UMovieGraphVariable* FindGraphVariableByPropertyName(const FName InPropertyName) const;

	/**
	 * Gets the assignments whose value the provided graph variable evaluates to in this container's context (eg, for a shot's assignments,
	 * in that shot): the assignments of an enabled override that takes precedence over this one (a shot's own override of a variable that
	 * its own graph shares with the primary graph takes precedence over the shot's override of the primary graph), else this container if
	 * its override is enabled, else the assignments it inherits from (see GetInheritedValueSerializedString()). Returns nullptr if the graph
	 * variable's default value is used.
	 */
	UE_API UMovieJobVariableAssignmentContainer* FindAssignmentsUsedForEvaluation(const UMovieGraphVariable* InGraphVariable);

	/**
	 * Returns true if any variable assignment in this container has its override enabled. Only variables that are still exposed in the
	 * associated graph count (like during evaluation), and variables restricted to the job level don't count if bExcludeJobOnlyVariables is
	 * true (eg, for a shot's override of the primary graph, which evaluation skips for them). If the graph isn't loaded, every enabled
	 * override counts. If OutVariableNames is provided, the names of the variables with an enabled override are added to it (other than
	 * those whose graph isn't loaded).
	 */
	UE_API bool HasEnabledVariableAssignment(const bool bExcludeJobOnlyVariables = false, TArray<FString>* OutVariableNames = nullptr) const;

	/**
	 * Updates the stored variable overrides to reflect the graph preset. Existing overrides will be updated to match
	 * the graph variable name, value type, object type, and container type. Additionally, stale overrides that have no
	 * corresponding graph variable will be removed, and overrides will be created for graph variables which do not have
	 * existing overrides. New overrides start disabled, with the graph variable's default value. If a variable's type
	 * changed, its override is disabled and its value is set to the graph variable's default value (a warning is logged
	 * if the override was enabled). Variables with Expose as Override disabled never get an override, and any existing
	 * override for such a variable is removed.
	 *
	 * The resulting layout depends only on the graph's variables, so containers for the same graph end up with the same property bag
	 * struct. Containers saved with an older layout are rewritten to it the first time they are updated; their values and enable
	 * states are kept.
	 *
	 * @param bExcludeJobOnlyVariables	If true, variables restricted to the job level are excluded; any existing override
	 *									for such a variable is removed. Set only when this container holds a shot's
	 *									override of a higher-level (job) graph -- not for a container that represents a
	 *									graph's own base level (eg, the job's own graph, or a shot's own dedicated graph
	 *									preset), since restricted variables are still meant to be settable there.
	 */
	UFUNCTION(BlueprintCallable, Category = "Graph")
	UE_API void UpdateGraphVariableOverrides(bool bExcludeJobOnlyVariables = false);
#endif

protected:
	/**
	 * Add a variable assignment for the graph. Returns true if the variable was added or it already exists,
	 * else false.
	 */
	UE_API bool AddVariableAssignment(const UMovieGraphVariable* InGraphVariable);
	
	/**
	 * Finds a variable assignment for the provided variable, or adds one if one does not already exist (and
	 * bAddIfNotExists is set to true). Returns nullptr if the operation failed. 
	 */
	UE_API bool FindOrGenerateVariableOverride(const UMovieGraphVariable* InGraphVariable, FPropertyBagPropertyDesc* OutPropDesc = nullptr,
		FPropertyBagPropertyDesc* OutEditConditionPropDesc = nullptr, bool bGenerateIfNotExists = true);

	/** Generates a variable override for the provided variable, as well as the associated EditCondition for it. */
	UE_API bool GenerateVariableOverride(const UMovieGraphVariable* InGraphVariable, FPropertyBagPropertyDesc* OutPropDesc = nullptr,
		FPropertyBagPropertyDesc* OutEditConditionPropDesc = nullptr);

	/** Given a graph variable, retrieve the hidden internal name used by our actual property bag. */
	UE_API FName ConvertVariableToInternalName(const UMovieGraphVariable* InGraphVariable) const;

private:
	/** Lets MoviePipeline::RefreshVariableAssignments() call SyncNonOverriddenValues(). */
	friend struct UE::MovieGraph::Private::FVariableAssignmentContainerAccess;

	/**
	 * Gets the assignments that the assignment for the provided graph variable inherits its value from while its override is disabled (see
	 * GetInheritedValueSerializedString()), or nullptr if it inherits the graph variable's default value.
	 */
	UMovieJobVariableAssignmentContainer* FindInheritedAssignments(const UMovieGraphVariable* InGraphVariable) const;

#if WITH_EDITOR
	/**
	 * Gets the assignments whose enabled override of the provided graph variable takes precedence over this assignment during evaluation,
	 * whether or not this assignment's override is enabled: for a shot's override of the primary (job) graph, the shot's assignments for its
	 * own graph, if the variable's graph is the shot's own graph (or one of its subgraphs) and their override of the variable is enabled.
	 * Returns nullptr if there are none.
	 */
	UMovieJobVariableAssignmentContainer* FindOverridingAssignments(const UMovieGraphVariable* InGraphVariable) const;

	/**
	 * Copies the inherited value (see GetInheritedValueSerializedString()) into each assignment whose override is disabled, unless the
	 * assignment's value was changed since its inherited value was last copied in. Enabled overrides are never changed; one that has no
	 * record of a copied-in value (eg, in a container saved before records were kept) gets its current inherited value recorded, so that
	 * its value is kept if the override is disabled later. Called when the assignments are refreshed (see
	 * MoviePipeline::RefreshVariableAssignments()), after UpdateGraphVariableOverrides().
	 *
	 * Note that an assignment which is set to exactly its current inherited value cannot be told apart from one that was never changed,
	 * so it follows later changes to the inherited value while its override is disabled.
	 */
	void SyncNonOverriddenValues();
#endif

#if WITH_EDITORONLY_DATA
	/** Gets the GUID of the graph variable that the provided property desc belongs to (from its metadata), or an invalid GUID. */
	static FGuid GetVariableGuidFromPropertyDesc(const FPropertyBagPropertyDesc& InPropertyDesc);
#endif

	/* The metadata key on properties that is associated with a value which identifies a graph variable (by GUID). */
	static inline FName VariableGuidMetaDataKey = FName(TEXT("VariableGUID"));
	
	/* The metadata key on properties that is associated with a tooltip value. */
	static inline FName ToolTipMetaDataKey = FName(TEXT("ToolTip"));

	/* The metadata key on properties that is associated with the variable's category. */
	static inline FName CategoryMetaDataKey = FName(TEXT("Category"));

	/* The metadata key on properties that is associated with the variable's display name. */
	static inline FName DisplayNameMetaDataKey = FName(TEXT("DisplayName"));
	
	/* The metadata key on property bag properties that allows them to show up grouped in the details panel. */
	static inline FName EnableCategoriesMetaDataKey = FName(TEXT("EnableCategories"));
	
	/** The properties managed by this object. */
	UPROPERTY(EditAnywhere, meta=(ShowOnlyInnerProperties, FixedLayout), Category = "Value")
	FInstancedPropertyBag Value;

	/** The graph preset associated with the variable overrides. */
	UPROPERTY()
	TSoftObjectPtr<UMovieGraphConfig> GraphPreset;

#if WITH_EDITORONLY_DATA
	/**
	 * Per graph variable (by GUID), the inherited value that was last copied into the variable's assignment (see
	 * SyncNonOverriddenValues()). Used to tell an assignment that still holds its inherited value apart from one that was changed while
	 * its override was disabled.
	 */
	UPROPERTY()
	TMap<FGuid, FString> LastSyncedInheritedValues;
#endif

#if WITH_EDITOR
	/**
	 * The bag struct that UpdateGraphVariableOverrides() last left the bag with, and a hash of the variable data it was built from. While
	 * neither changes, updates can skip rebuilding the descs (updates happen far more often than the graph's variables change, eg, on each
	 * graph evaluation). Not saved, so the first update after a load or duplication always does the full check.
	 */
	TWeakObjectPtr<const UPropertyBag> UpToDateBagStruct;
	uint64 UpToDateVariablesHash = 0;
#endif
};

#undef UE_API
