// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// InteractiveToolsFramework
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditInteractiveTools
#include "Tools/CharacterEditInteractiveTool.h"

// MetaHumanTechEditInteractiveTools
#include "Tools/MetaHumanSkeletalMeshEditManipulatorMechanic.h"

#include "MetaHumanSkeletalMeshEditInteractiveTool.generated.h"

class UMetaHumanSkeletalMeshEditTool;

/** Manipulator settings shown in the tool's details panel. The host tool forwards these into the mechanic. */
UCLASS()
class UMetaHumanSkeletalMeshEditInteractiveToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** Scales the manipulator handles in the viewport. This is a world-space scale, so handles still shrink as the camera pulls back; raise it when precision clicking is difficult. */
	UPROPERTY(EditAnywhere, Category = "Manipulators", meta = (UIMin = "0", UIMax = "5", ClampMin = "0", ClampMax = "5"))
	float Size = 1.0f;

	/** Mouse interaction speed of the manipulators. */
	UPROPERTY(EditAnywhere, Category = "Manipulators", meta = (UIMin = "0.01", UIMax = "1", ClampMin = "0.01", ClampMax = "1"))
	float Speed = 0.2f;

	/** Hide the other manipulators while dragging. */
	UPROPERTY(EditAnywhere, Category = "Manipulators")
	bool bHideWhileDragging = true;

	/** When enabled, edits made to one side of the face are automatically mirrored to the other. Disable to sculpt asymmetric features. */
	UPROPERTY(EditAnywhere, DisplayName = "Symmetric Manipulation", Category = "Manipulators")
	bool bSymmetricModeling = true;

	/** Whether the active mode can add manipulators. Hides AddPreviewLineLength in Move mode. Stamped by the tool, not the user. */
	UPROPERTY(meta = (TransientToolProperty))
	bool bSupportsAddPreview = true;

	/** Length of the line that marks where Ctrl-click adds a manipulator. Set to 0 to hide it. */
	UPROPERTY(EditAnywhere, Category = "Manipulators", meta = (UIMin = "0", UIMax = "20", ClampMin = "0", EditCondition = "bSupportsAddPreview", EditConditionHides))
	float AddPreviewLineLength = 5.0f;
};

/**
 * Builds the skeletal mesh edit interactive tool once the host has published the per-character
 * UMetaHumanSkeletalMeshEditTool to the tool manager's context object store.
 */
UCLASS()
class UMetaHumanSkeletalMeshEditInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface

	/** Which manipulator mode the built tool operates on. The host sets this per palette command (Sculpt vs Move). */
	EMetaHumanSkeletalMeshEditManipulatorMode ManipulatorMode = EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt;

	/** Registry key of the host UMetaHumanSkeletalMeshEditTool the built tool resolves. Set by the mode before registration. */
	FName ToolName;
};

/**
 * ITF shell over the host-owned UMetaHumanSkeletalMeshEditTool. Setup resolves that model from the tool
 * registry and hosts a UMetaHumanSkeletalMeshEditManipulatorMechanic for the active manipulator mode.
 */
UCLASS()
class UMetaHumanSkeletalMeshEditInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnTick(float DeltaTime) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	//~End UInteractiveTool interface

	/**
	 * Which manipulator mode (sculpt landmarks vs move gizmos) this tool displays. Stamped by the builder before
	 * Setup, like the inherited ToolName, and must not change afterwards: Shutdown must save the settings cache
	 * under the same key Setup restored from.
	 */
	UPROPERTY()
	EMetaHumanSkeletalMeshEditManipulatorMode ManipulatorMode = EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt;

	/**
	 * The host-owned edit model this tool's mechanic visualizes and mutates, resolved from the context-object-store
	 * registry at Setup. The mechanic pulls this on demand via GetParentTool() rather than caching its own copy, so
	 * this is the single place the model reference lives. Null before Setup completes or if the host has not
	 * published a model under ToolName.
	 */
	UMetaHumanSkeletalMeshEditTool* GetEditTool() const;

private:
	/** Pushes the current property values into the mechanic. */
	void ApplyManipulatorProperties();

	/** Backing field for GetEditTool(), resolved from the context-object-store tool registry at Setup. */
	UPROPERTY()
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> EditTool;

	/** The interaction mechanic that renders the manipulator handles and forwards drags into the model. */
	UPROPERTY()
	TObjectPtr<UMetaHumanSkeletalMeshEditManipulatorMechanic> ManipulatorMechanic;

	/** Manipulator settings shown in the tool's details panel. */
	UPROPERTY()
	TObjectPtr<UMetaHumanSkeletalMeshEditInteractiveToolProperties> Properties;
};