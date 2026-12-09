// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Templates/SubclassOf.h"

// Engine
#include "Engine/EngineTypes.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/PropertyText.h"
#include "UObject/WeakObjectPtr.h"

// InteractiveToolsFramework
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

// CharacterEditInteractiveTools
#include "Tools/CharacterEditInteractiveTool.h"

#include "CharacterEditAssemblyInteractiveTool.generated.h"

class UCharacterEditAssemblyTool;
class UCharacterEditAssemblyBuildInputAPI;
class UCharacterEditAssemblyInteractiveTool;
class UMetaHumanCollectionPipeline;

/**
 * Details-panel surface for the assembly tool: pick a pipeline class, an appearance, and a destination.
 */
UCLASS()
class UCharacterEditAssemblyToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	// The pipeline to assemble with.
	UPROPERTY(EditAnywhere, Category = "Assembly Selection", meta = (GetAllowedClasses = "GetAllowedPipelineClasses"))
	TSubclassOf<UMetaHumanCollectionPipeline> PipelineClass;

	// The configured instance of PipelineClass. Not shown in the panel; for code that reads it directly.
	UPROPERTY()
	TObjectPtr<UMetaHumanCollectionPipeline> Pipeline;

	// Appearance the character is assembled with.
	UPROPERTY(EditAnywhere, Category = "Assembly Selection", meta = (GetOptions = "GetAppearanceOptions"))
	FName Appearance;

	// Assemble with the appearance's materials baked. Shown only while the selected appearance supports baking.
	UPROPERTY(EditAnywhere, Category = "Assembly Selection", DisplayName = "Bake Materials", meta = (EditCondition = "bCanBakeAppearance", EditConditionHides, HideEditConditionToggle))
	bool bBakeMaterials = true;

	// Whether the selected appearance supports baking. Not shown in the panel; drives bBakeMaterials' visibility.
	UPROPERTY()
	bool bCanBakeAppearance = false;

	// Content folder the assembled assets are written to, under <Destination>/<CharacterName>.
	UPROPERTY(EditAnywhere, Category = "Targets", DisplayName = "Root Directory", meta = (ContentDir))
	FDirectoryPath UnpackFolderPath{ TEXT("/Game/FortHumans") };

	// Name the assembled assets and folder use. Empty falls back to the character asset's own name.
	UPROPERTY(EditAnywhere, Category = "Targets", DisplayName = "Name")
	FName CharacterName;

	// The shell that owns this property set. Weak: it outlives this property set, but only just
	TWeakObjectPtr<UCharacterEditAssemblyInteractiveTool> OwningTool;

private:

	/**
	 * Restricts the PipelineClass picker to the host's configured base class.
	 */
	UFUNCTION()
	TArray<UClass*> GetAllowedPipelineClasses() const;

	/**
	 * Backs Appearance's combobox with the host's build-input API's appearances.
	 *
	 * Key/display-name pairs: the combobox shows the display name and stores the key.
	 */
	UFUNCTION()
	TArray<FPropertyTextFName> GetAppearanceOptions() const;
};

/**
 * Builds a UCharacterEditAssemblyInteractiveTool, configured with the mode's ToolName and DisplayName.
 * Buildable only once the host has published that tool to the registry.
 */
UCLASS()
class UCharacterEditAssemblyInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	// Registry key of the assembly tool the built tool resolves. Set by the mode before registration.
	FName ToolName;

	// Display name stamped onto the built tool. Set by the mode before registration.
	FText DisplayName;

	//~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface
};

/**
 * Thin toggle-button shell over a host-owned UCharacterEditAssemblyTool. Resolves the host tool from the
 * registry by ToolName and drives it via a standard property set, so the mode toolkit needs no special case.
 */
UCLASS()
class UCharacterEditAssemblyInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	//~End UInteractiveTool interface

	//~Begin UInteractiveTool interface
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	//~End UInteractiveTool interface

	/** True if Appearance is one of BuildInputAPI's offered keys, or if it offers none. */
	bool IsAppearanceValid() const;

	/** True if BuildInputAPI offers Appearance with baking support. */
	bool CanBakeAppearance() const;

	/** Runs the host tool's pipeline with the current property-set options. Called by the details-panel button. */
	void RunAssembly();

	// Display name shown for this tool in the mode panel. Set by the builder before Setup.
	FText DisplayName;

	// The host-owned assembly model, resolved at Setup.
	UPROPERTY()
	TObjectPtr<UCharacterEditAssemblyTool> HostTool;

	// The host's build-input source, resolved at Setup. Optional: without one, the host tool uses its own source, if any.
	UPROPERTY()
	TObjectPtr<UCharacterEditAssemblyBuildInputAPI> BuildInputAPI;

	// The details-panel property set published as this tool's only property source.
	UPROPERTY()
	TObjectPtr<UCharacterEditAssemblyToolProperties> Properties;

protected:

	/** Pushes the host's selection into the property set, re-points Pipeline at the matching instance, and refreshes the details view. */
	void RefreshPropertiesFromHost();
};
