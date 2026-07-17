// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/MovieGraphNode.h"
#include "MovieRenderPipelineDataTypes.h"

#include "MovieGraphSetCVarValueNode.generated.h"

#define UE_API MOVIERENDERPIPELINECORE_API

/** A node which can set a specific console variable's value. */
UCLASS(MinimalAPI)
class UMovieGraphSetCVarValueNode : public UMovieGraphSettingNode
{
	GENERATED_BODY()
public:
	UE_API UMovieGraphSetCVarValueNode();

	UE_API virtual FString GetNodeInstanceName() const override;
	UE_API virtual EMovieGraphBranchRestriction GetBranchRestriction() const override;
	UE_API virtual void UpdateTelemetry(FMoviePipelineShotRenderTelemetry* InTelemetry) const override;
	UE_API virtual TArray<FMovieGraphPropertyInfo> GetOverrideablePropertyInfo() const override;
	UE_API virtual TArray<FPropertyBagPropertyDesc> GetDynamicPropertyDescriptions() const override;
	
	/**
	 * CVar names contain characters that property bags reject, so they are encoded for storage. Pins and node-level
	 * dynamic-property APIs use the original CVar name. GetDynamicPropertiesView() is a direct property-bag view and
	 * therefore returns and accepts the encoded names exposed by these mapping functions.
	 */
	UE_API virtual FName GetDynamicPropertyStorageName(const FName& InExposedName) const override;

	UE_API virtual FName GetDynamicPropertyExposedName(const FName& InStorageName) const override;
	UE_API virtual bool GetDynamicPropertyValue(FName PropertyName, FString& OutValue) override;
	UE_API virtual bool GetCustomPromotionDefaultValue(const FMovieGraphPropertyInfo& InPropertyInfo, FString& OutSerializedValue) const override;
	UE_API virtual void PrepareForFlattening(const UMovieGraphSettingNode* InSourceNode) override;
	UE_API virtual void Serialize(FArchive& Ar) override;
	UE_API virtual void PostLoad() override;

	/** Returns one resolved value for each enabled, non-empty CVar name. Later duplicate entries take precedence. */
	UE_API TArray<TPair<FString, float>> GetConsoleVariableValues() const;

#if WITH_EDITOR
	UE_API virtual FString GetNodeInstanceNameForDisplay() const override;
	UE_API virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
	UE_API virtual FText GetMenuCategory() const override;
	UE_API virtual FText GetKeywords() const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;

	//~ Begin UObject interface
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditUndo() override;
	//~ End UObject interface
#endif

public:
	/** Console variables set by this node. Disabled entries are retained but ignored during evaluation. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings")
	TArray<FMoviePipelineConsoleVariableEntry> ConsoleVariables;

	/** Deprecated: Add an entry to ConsoleVariables instead. */
	UE_DEPRECATED(5.9, "Use ConsoleVariables instead.")
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle, DeprecatedProperty, DeprecationMessage = "Use ConsoleVariables instead."))
	uint8 bOverride_Name : 1;

	/** Deprecated: Add an entry to ConsoleVariables instead. */
	UE_DEPRECATED(5.9, "Use ConsoleVariables instead.")
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle, DeprecatedProperty, DeprecationMessage = "Use ConsoleVariables instead."))
	uint8 bOverride_Value : 1;

	/** Deprecated: Add an entry to ConsoleVariables instead. */
	UE_DEPRECATED(5.9, "Use ConsoleVariables instead.")
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_Name", DeprecatedProperty, DeprecationMessage = "Use ConsoleVariables instead."))
	FString Name;

	/** Deprecated: Add an entry to ConsoleVariables instead. */
	UE_DEPRECATED(5.9, "Use ConsoleVariables instead.")
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_Value", DeprecatedProperty, DeprecationMessage = "Use ConsoleVariables instead."))
	float Value = 0.f;

private:

#if WITH_EDITORONLY_DATA
	/** Previous row names, used to reconcile dynamic pins after array edits. */
	UPROPERTY(Transient)
	TArray<FString> CachedConsoleVariableNames;
#endif

	/** Migrates the deprecated single-CVar properties and exposed pins into the array representation. */
	void MigrateLegacyProperties();

	/** Rebuilds the dynamic property bag and pins from the current CVar entries. */
	void RefreshDynamicProperties();

	/** Returns array entries plus any active deprecated entry, ordered for evaluation precedence. */
	TArray<FMoviePipelineConsoleVariableEntry> GetConsoleVariablesForEvaluation() const;

	/** Returns the effective row default for a CVar, preferring the last enabled duplicate. */
	float GetDefaultValueForCVar(FName CVarName) const;

#if WITH_EDITOR
	/** Reconciles cached and current row names so exposed pins survive renames and disappear after deletion. */
	void ReconcileConsoleVariableNames(bool bAllowRenames);

	/** Removes a property's exposed-pin state and breaks its runtime pin connections. */
	void RemoveExposedProperty(FName PropertyName);

	/** Renames an exposed property and its pins, coalescing with an already-exposed destination when necessary. */
	void RenameExposedProperty(FName OldPropertyName, FName NewPropertyName);

	/** Caches normalized row names for reconciliation after the next edit. */
	void UpdateCachedConsoleVariableNames();
#endif
};

#undef UE_API
