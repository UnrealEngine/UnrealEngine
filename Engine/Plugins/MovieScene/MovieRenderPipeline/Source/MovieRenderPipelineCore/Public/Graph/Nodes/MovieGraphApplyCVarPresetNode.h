// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/MovieGraphNode.h"

#include "MovieGraphApplyCVarPresetNode.generated.h"

#define UE_API MOVIERENDERPIPELINECORE_API

class IMovieSceneConsoleVariableTrackInterface;
class UConsoleVariablesAsset;

/** A node which can apply a console variable preset. */
UCLASS(MinimalAPI)
class UMovieGraphApplyCVarPresetNode : public UMovieGraphSettingNode
{
	GENERATED_BODY()
	
public:
	UMovieGraphApplyCVarPresetNode() = default;

	/**
	 * Gets the preset that this node applies. A valid deprecated ConsoleVariablePreset assignment takes precedence until
	 * evaluation moves it to ConsoleVariablePresetAsset. Connected pins can then replace the migrated value during flattening.
	 */
	UE_API UConsoleVariablesAsset* GetPresetAsset() const;

	/**
	 * Identifies the node by its path if the preset is exposed as a pin (so nodes driven by different variables are not merged during
	 * flattening), otherwise by the preset's name.
	 */
	UE_API virtual FString GetNodeInstanceName() const override;
	UE_API virtual EMovieGraphBranchRestriction GetBranchRestriction() const override;
	UE_API virtual void UpdateTelemetry(FMoviePipelineShotRenderTelemetry* InTelemetry) const override;
	UE_API virtual TArray<FMovieGraphPropertyInfo> GetOverrideablePropertyInfo() const override;
	UE_API virtual TArray<FPropertyBagPropertyDesc> GetDynamicPropertyDescriptions() const override;
	UE_API virtual bool GetDynamicPropertyValue(const FName PropertyName, FString& OutValue) override;
	UE_API virtual void TogglePromotePropertyToPin(const FName& PropertyName) override;
	UE_API virtual void PrepareForEvaluation() override;
	UE_API virtual void PrepareForFlattening(const UMovieGraphSettingNode* InSourceNode) override;

	/**
	 * Gets the name and resolved value of any cvars that were overridden via promoted pins. This method only makes sense to call on a
	 * flattened (resolved) node.
	 */
	UE_API TArray<TPair<FString, float>> GetConsoleVariableOverrides() const;

#if WITH_EDITOR
	/** Gets the preset's name, which is more readable than the path that GetNodeInstanceName() returns for an exposed preset. */
	UE_API virtual FString GetNodeInstanceNameForDisplay() const override;
	UE_API virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
	UE_API virtual FText GetMenuCategory() const override;
	UE_API virtual FText GetKeywords() const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
#endif

	//~ Begin UObject interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void PostEditImport() override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject interface

private:
	/**
	 * Moves the deprecated ConsoleVariablePreset (and its override flag) into ConsoleVariablePresetAsset, then clears the deprecated
	 * property. A stale exposed entry for the deprecated property (which never had a pin, because interface properties can't be pins) is
	 * removed; the preset isn't exposed in its place.
	 */
	void MigrateDeprecatedPreset();

	/** Gets the preset that determines the per-cvar dynamic properties. */
	UConsoleVariablesAsset* GetDynamicPropertySchemaPreset() const;

	friend struct FMovieGraphApplyCVarPresetNodeTestAccessor;

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_ConsoleVariablePresetAsset : 1;

	UE_DEPRECATED(6.0, "Use bOverride_ConsoleVariablePresetAsset instead.")
	UPROPERTY(BlueprintReadWrite, Category = Overrides, meta = (DeprecatedProperty, DeprecationMessage = "Use bOverride_ConsoleVariablePresetAsset instead."))
	uint8 bOverride_ConsoleVariablePreset : 1;

	/** The console variable preset that should be applied. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", DisplayName = "Console Variable Preset", meta = (EditCondition = "bOverride_ConsoleVariablePresetAsset"))
	TObjectPtr<UConsoleVariablesAsset> ConsoleVariablePresetAsset;

	/**
	 * The console variable preset that should be applied. Deprecated because interface properties can't be exposed as pins or promoted to
	 * variables. When the node is loaded, pasted, or edited, a value here is moved to ConsoleVariablePresetAsset and this is cleared.
	 */
	UE_DEPRECATED(6.0, "Use ConsoleVariablePresetAsset instead. This is None after the node is loaded, because its value is moved to ConsoleVariablePresetAsset, so assigning None here does not clear the preset; set ConsoleVariablePresetAsset to None instead.")
	UPROPERTY(BlueprintReadWrite, Category = "Settings", meta = (DeprecatedProperty, DeprecationMessage = "Use ConsoleVariablePresetAsset instead. This is None after the node is loaded, because its value is moved to ConsoleVariablePresetAsset, so assigning None here does not clear the preset; set ConsoleVariablePresetAsset to None instead."))
	TScriptInterface<IMovieSceneConsoleVariableTrackInterface> ConsoleVariablePreset;

private:
	/**
	 * Set on a flattened node to the source node's authored preset, so its per-cvar dynamic properties stay the same when a pin or variable
	 * replaces ConsoleVariablePresetAsset during flattening. Overrides of cvars the replacement preset doesn't contain are then still applied.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UConsoleVariablesAsset> DynamicPropertySchemaPreset;
};

#undef UE_API
