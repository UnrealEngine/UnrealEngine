// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/DeveloperSettings.h"
#include "Logging/LogVerbosity.h"
#include "UObject/NameTypes.h"
#include "RewindDebuggerVLogSettings.generated.h"

/**
 * Settings for the Rewind Debugger Visual Logger integration.
 */
UCLASS(Config=EditorPerProjectUserSettings, meta=(DisplayName="Rewind Debugger - Visual Logging"))
class URewindDebuggerVLogSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	URewindDebuggerVLogSettings();

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
#endif

	virtual FName GetCategoryName() const override;
	virtual void PostInitProperties() override;

	UE_DEPRECATED(5.8, "Use DisplayCategoryVerbosities via Get/SetCategoryVerbosity instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use DisplayCategoryVerbosities instead."))
	uint8 DisplayVerbosity = ELogVerbosity::Display;

	UE_DEPRECATED(5.9, "Use UVisualLoggerUserSettings::DisplayCategoryStates instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use UVisualLoggerUserSettings::DisplayCategoryStates instead."))
	TSet<FName> DisplayCategories;

	UE_DEPRECATED(5.9, "Use UVisualLoggerUserSettings::DisplayCategoryStates instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use UVisualLoggerUserSettings::DisplayCategoryStates instead."))
	TMap<FName, uint8> DisplayCategoryVerbosities;

	/**
	 * Scopes both replay and live draw to the RewindDebugger's debugged-objects tree.
	 * When no objects are tracked the live path falls back to drawing everything so the viewport is never empty before any tracks exist.
	 * The replay path renders nothing in that case (it iterates the tracked set only).
	 * A tracked object covers the children that redirect into it and the owner it redirects to: selecting a pawn shows what is logged against its controller.
	 * Pawn-to-controller coverage works when replaying a trace file; other redirects (component to actor, sense to perception system) resolve only while the objects are alive.
	 * Redirects registered between two pushes are not auto-propagated; clicking a track or toggling this setting forces a refresh.
	 * The controller a pawn resolves to is the one holding it when the selection was pushed, so scrubbing across a repossession keeps the old one until the track is re-selected.
	 * Set to 'false' to render every VLog entry regardless of the selection.
	 */
	UPROPERTY(EditAnywhere, Config, Category = VisualLogger, meta = (DisplayName = "Selected Objects Only"))
	bool bSelectedObjectsOnly = true;

	/**
	 * Whether the formatted VLog log line entries (UE_VLOG / UE_VLOG_UELOGF) are drawn as a top-left HUD text block.
	 * World-space shape primitives and per-shape descriptions are not affected.
	 * Gates both the trace-replay path (FVisualLogEntryRenderer::RenderLogEntry) and the live PIE echo drain (FRewindDebuggerVLog::OnShowDebugInfo).
	 */
	UPROPERTY(EditAnywhere, Config, Category = VisualLogger, meta = (DisplayName = "Show HUD Log Lines"))
	bool bDrawLogEntriesOnHUD = false;

	static TNotNull<URewindDebuggerVLogSettings*> Get();
};
