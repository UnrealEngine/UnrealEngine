// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "EditorGizmos/EditorTRSGizmo.h"
#include "Engine/DeveloperSettings.h"

#include "EditorTRSSettings.generated.h"

#define UE_API EDITORTRSGIZMO_API

/** NOTE: This is a temporary settings object, to serialize/persist various dev properties.
 * These should be moved to FGizmosParameters when complete, if needed. */
UCLASS(MinimalAPI, BlueprintType, Config = EditorPerProjectUserSettings, meta = (DisplayName = "Gizmos (5.8 Experimental)"))
class UEditorTRSSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UEditorTRSSettings();

	UPROPERTY(Config, EditAnywhere, Category = "Experimental")
	FTransformGizmoStyle Style;

	UPROPERTY(Config, EditAnywhere, Category = "Experimental")
	FTransformGizmoInteraction Interaction;

	UPROPERTY(Config, EditAnywhere, Category = "Experimental")
	FGizmoDebugSettings Debug;

	// Serialize, but don't show in project settings
	UE_API virtual bool SupportsAutoRegistration() const override { return false; }

	UE_API virtual void PostInitProperties() override;
	UE_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;

protected:
	UE_API void OnTransformSettingChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);
};

/** NOTE: This is a temporary settings object, visible to users in Editor Settings (unlike UEditorTRSSettings). */
UCLASS(MinimalAPI, BlueprintType, Config = EditorPerProjectUserSettings, meta = (DisplayName = "Gizmos (5.8 Experimental)"))
class UEditorTRSEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Toggle to enable use of the Experimental Gizmo targeted for UE 5.8. */
	UPROPERTY(Config, EditAnywhere, Category = "Experimental", DisplayName = "Enable Experimental Gizmo (5.8)")
	bool bEnableExperimentalGizmo58 = false;

	UE_API void SetEnableExperimentalGizmo58(bool bInEnable);

	UE_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;

private:
	void OnToggleExperimentalGizmoInternal();
};

#undef UE_API
