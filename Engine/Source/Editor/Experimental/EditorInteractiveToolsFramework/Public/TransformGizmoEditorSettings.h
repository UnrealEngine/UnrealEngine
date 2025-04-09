// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "EditorGizmos/TransformGizmo.h"

#include "TransformGizmoEditorSettings.generated.h"

UCLASS(BlueprintType, Config = EditorPerProjectUserSettings, meta = (DisplayName = "Transform Gizmo"))
class EDITORINTERACTIVETOOLSFRAMEWORK_API UTransformGizmoEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UTransformGizmoEditorSettings(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& InPropertyChangedEvent) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif

	UPROPERTY(Config, EditAnywhere, Category = "Transform Gizmo", meta = (ShowOnlyInnerProperties))
	FGizmosParameters GizmosParameters;

	UPROPERTY(Config, EditAnywhere, Category = "Transform Gizmo", DisplayName = "Transform Gizmo Size", meta = (ClampMin = "-10.0", ClampMax = "150.0"))
	float TransformGizmoSize = 0.0f;
	//~ End Transform Gizmo Category

	//~ Begin Legacy Gizmo Category

	/** If true, legacy gizmos will be used. */
	UPROPERTY(Config, EditAnywhere, Category = "Legacy Gizmo", DisplayName = "Enable Legacy Gizmo")
	bool bEnableLegacyGizmo = true;

	/**
	 * Allow arcball rotation with rotate widget
	 * (updates the setting with the same name found in Level Editor Viewport Settings)
	 */
	UPROPERTY(EditAnywhere, Category = "Legacy Gizmo", DisplayName = "Enable Arcball Rotate", meta = (EditCondition = "bEnableLegacyGizmo"))
	bool bEnableArcballRotate;

	/**
	 * Allow screen rotation with rotate widget
	 * (updates the setting with the same name found in Level Editor Viewport Settings)
	 */
	UPROPERTY(EditAnywhere, Category = "Legacy Gizmo", DisplayName = "Enable Screen Rotate", meta = (EditCondition = "bEnableLegacyGizmo"))
	bool bEnableScreenRotate;

	/**
	 * If true, the Edit widget of a transform will display the axis
	 * (updates the setting with the same name found in Level Editor Viewport Settings)
	 */
	UPROPERTY(EditAnywhere, Category = "Legacy Gizmo", DisplayName = "Enable Axis drawing for Transform Edit Widget", meta = (EditCondition = "bEnableLegacyGizmo"))
	bool bEnableAxisDrawing;

	/**
	 * Allow translate/rotate widget
	 * (updates the setting with the same name found in Level Editor Viewport Settings)
	 */
	UPROPERTY(EditAnywhere, Category = "Legacy Gizmo", DisplayName = "Enable Combined Translate/Rotate Widget", meta = (EditCondition = "bEnableLegacyGizmo"))
	bool bEnableCombinedTranslateRotate;
	//~ End Legacy Gizmo Category

public:
	void SetUsesLegacyGizmo(bool bInUseLegacyGizmo);
	bool UsesLegacyGizmo() const;
	bool UsesNewTRSGizmo() const;

	void SetGizmosParameters(const FGizmosParameters& InGizmosParameters);
	void SetTransformGizmoSize(float InTransformGizmoSize);

private:
	void BroadcastNewTRSGizmoChange() const;
	void BroadcastGizmosParametersChange() const;

	void OnLegacySettingChanged(FName InPropertyName);
};
