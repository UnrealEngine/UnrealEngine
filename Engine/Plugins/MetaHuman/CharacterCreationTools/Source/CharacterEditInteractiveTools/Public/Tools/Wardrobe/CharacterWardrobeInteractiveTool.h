// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Internationalization/Text.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

// InteractiveToolsFramework
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

// CharacterEditInteractiveTools
#include "Tools/CharacterEditInteractiveTool.h"

#include "CharacterWardrobeInteractiveTool.generated.h"

class UCharacterWardrobeTool;

/**
 * Builds a UCharacterWardrobeInteractiveTool. The mode registers one instance, configured with the registry
 * ToolName the built tool resolves and the DisplayName it shows. The tool is buildable only once the host has
 * published that tool to the context object store's registry.
 */
UCLASS(MinimalAPI)
class UCharacterWardrobeInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	/** Registry key of the wardrobe tool the built tool resolves. Set by the mode before registration. */
	FName ToolName;

	/** Display name stamped onto the built tool. Set by the mode before registration. */
	FText DisplayName;

	//~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface
};

/**
 * The wardrobe interactive tool: a thin toggle-button shell over a host-owned UCharacterWardrobeTool. It
 * resolves its host tool from the context object store's tool registry by ToolName and exposes it to the mode
 * toolkit directly (no property set / details customisation needed).
 */
UCLASS(MinimalAPI)
class UCharacterWardrobeInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	//~End UInteractiveTool interface

	/** Returns the host-owned wardrobe model so the toolkit can build the panel widget directly. */
	UCharacterWardrobeTool* GetHostTool() const { return HostTool; }

	/** Display name shown for this tool in the mode panel. Set by the builder before Setup. */
	FText DisplayName;

protected:
	/** The host-owned wardrobe model resolved at Setup. */
	UPROPERTY()
	TObjectPtr<UCharacterWardrobeTool> HostTool;
};

/**
 * Builds a UCharacterWardrobeDetailsInteractiveTool. Identical to the wardrobe builder (same registry ToolName,
 * so it resolves the same host UCharacterWardrobeTool) but stamps out the distinct details-tool type the toolkit
 * detects to show the per-item parameter details panel instead of the browser.
 */
UCLASS(MinimalAPI)
class UCharacterWardrobeDetailsInteractiveToolBuilder : public UCharacterWardrobeInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveToolBuilder interface
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface
};

/**
 * The wardrobe details interactive tool
 */
UCLASS(MinimalAPI)
class UCharacterWardrobeDetailsInteractiveTool : public UCharacterWardrobeInteractiveTool
{
	GENERATED_BODY()
};
