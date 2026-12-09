// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "Engine/DeveloperSettings.h"
#include "EditorViewportCameraSpeedSettings.h"
#include "SkeletalDebugRendering.h"
#include "Templates/SharedPointer.h"
#include "DataflowEditorOptions.generated.h"

class FDataflowSharedBoneDrawConfig;

UENUM(BlueprintType)
enum class EDataflowConstructionViewportMousePanButton : uint8
{
	/** Right Mouse Button */
	Right = 0,

	/** Middle Mouse Button */
	Middle = 1,

	/** Either Right or Middle Mouse Button */
	RightOrMiddle = 2,
};

UENUM(BlueprintType)
enum class EDataflowEditorEvaluationMode : uint8
{
	/** Dataflow graph will evaluate automatically when values are changed */
	Automatic = 0,

	/** Dataflow graph will not eveluate until the user presses the evaluate button in the editor */
	Manual = 1,
};

/** Bones drawing settings of the Dataflow viewports, also edited from their viewport menus (see UE::Dataflow::BoneDrawing) */
USTRUCT()
struct FDataflowBoneDrawSettings
{
	GENERATED_BODY()

	/** EBoneDrawMode used to draw the skeletons exposed by the selected node outputs, None hides the bones */
	UPROPERTY()
	uint32 BoneDrawMode = EBoneDrawMode::Selected;

	/** Size of the drawn bones */
	UPROPERTY(EditAnywhere, Category = Bones, meta = (ClampMin = "0"))
	float BoneDrawSize = 1.f;

	/** Whether the bones are drawn with multiple colors instead of DefaultBoneColor */
	UPROPERTY(EditAnywhere, Category = Bones)
	bool bUseMultiColor = true;

	/** Color of the bones that are neither selected nor related to a selected bone */
	UPROPERTY(EditAnywhere, Category = Bones)
	FLinearColor DefaultBoneColor = FLinearColor(0.0f, 0.0f, 0.025f, 1.0f);

	/** Color of the selected bones */
	UPROPERTY(EditAnywhere, Category = Bones)
	FLinearColor SelectedBoneColor = FLinearColor(0.2f, 1.0f, 0.2f, 1.0f);

	/** Color of the children of the selected bones */
	UPROPERTY(EditAnywhere, Category = Bones)
	FLinearColor AffectedBoneColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);

	/** Color of the parents of the selected bones */
	UPROPERTY(EditAnywhere, Category = Bones)
	FLinearColor ParentOfSelectedBoneColor = FLinearColor(0.85f, 0.45f, 0.12f, 1.0f);
};

/** A settings class used to store and retreive user settings related to the Dataflow Editor */
UCLASS(HideCategories = Object, Config = EditorPerProjectUserSettings, Meta = (DisplayName = "Dataflow Editor"), MinimalAPI)
class UDataflowEditorOptions : public UDeveloperSettings
{
	GENERATED_UCLASS_BODY()

	/** FOV for the Construction viewport camera */
	UPROPERTY(config)
	float ConstructionViewFOV;

	/** FOV for the Simulation viewport camera */
	UPROPERTY(config)
	float SimulationViewFOV;

	/** Whether the Construction viewport has Auto or Fixed exposure */
	UPROPERTY(config)
	bool bConstructionViewFixedExposure;

	/** Whether the Simulation viewport has Auto or Fixed exposure */
	UPROPERTY(config)
	bool bSimulationViewFixedExposure;

	/** Preview Scene Profile for the Construction viewport */
	UPROPERTY(config)
	FString ConstructionProfileName;

	/** Preview Scene Profile for the Simulation viewport */
	UPROPERTY(config)
	FString SimulationProfileName;

	/** The default camera speed settings for the viewport */
	UPROPERTY(config)
	FEditorViewportCameraSpeedSettings ConstructionCameraSpeedSettings;

	UPROPERTY(config)
	FEditorViewportCameraSpeedSettings SimulationCameraSpeedSettings;

	/** Which mouse button controls camera panning in the Construction Viewport in 2D view mode */
	UPROPERTY(Config, EditAnywhere, Category = UI)
	EDataflowConstructionViewportMousePanButton ConstructionViewportMousePanButton;

	UPROPERTY(Config, EditAnywhere, Category = UI)
	EDataflowEditorEvaluationMode EditorEvaluationMode = EDataflowEditorEvaluationMode::Automatic;

	/** Whether hovering a Dataflow panel lets it take the keyboard focus on the next key press, instead of requiring a click first */
	UPROPERTY(Config, EditAnywhere, Category = UI)
	bool bPendingFocusOnHover = true;

	/** How the Dataflow viewports draw the skeletons */
	UPROPERTY(Config, EditAnywhere, Category = Viewport, meta = (ShowOnlyInnerProperties))
	FDataflowBoneDrawSettings BoneDrawSettings;

	/** Set the bone draw settings, and apply them to the drawn skeletons and the viewports */
	void SetBoneDrawSettings(const FDataflowBoneDrawSettings& InBoneDrawSettings, const bool bSaveConfig);

	/** Bone draw settings converted for the drawn skeletons, which read them when rendering so the changes apply without rebuilding them */
	TSharedRef<const FDataflowSharedBoneDrawConfig> GetBoneDrawConfig() const;

	// UDeveloperSettings overrides
	virtual FName GetCategoryName() const override;

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	virtual void PostReloadConfig(FProperty* PropertyThatWasLoaded) override;

private:
	/** Push the bone draw settings to the drawn skeletons, and redraw the viewports which they are shared by */
	void ApplyBoneDrawSettings() const;

	/** Shared with the drawn skeletons, which read it on the render thread */
	TSharedPtr<FDataflowSharedBoneDrawConfig> BoneDrawConfig;

};
