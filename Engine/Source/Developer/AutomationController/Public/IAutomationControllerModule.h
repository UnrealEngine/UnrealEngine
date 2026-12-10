// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "IAutomationControllerManager.h"

struct FAutomationExecutionEntry;

/** Editor-supplied action that ends the active PIE/play-map session. */
DECLARE_DELEGATE(FAutomationControllerRequestEndPlayMapDelegate);

/**
 * Delegate bound by the editor (UUnrealEdEngine) so AutomationController can request that the active
 * play-in-editor session be ended without AutomationController depending on UnrealEd. Unbound (no-op)
 * outside the editor.
 */
AUTOMATIONCONTROLLER_API FAutomationControllerRequestEndPlayMapDelegate& GetAutomationControllerRequestEndPlayMapDelegate();

/**
 * Emit test results in the format Gauntlet's AutomationLogParser expects.
 * Shares the file-scoped format #defines with ReportAutomationResult in
 * AutomationControllerManager.cpp. Both call sites use the same defines
 * but are not yet consolidated into a single code path.
 *
 * TODO: Refactor ReportAutomationResult to call these functions, making
 * them the single entry point for Gauntlet protocol emission.
 */
struct FAutomationResultEmitter
{
	AUTOMATIONCONTROLLER_API static void EmitTestStarted(const FString& Name, const FString& Path);
	AUTOMATIONCONTROLLER_API static void EmitTestCompleted(const FString& State, const FString& Name, const FString& Path);
	AUTOMATIONCONTROLLER_API static void EmitBeginEvents(const FString& Path);
	AUTOMATIONCONTROLLER_API static void EmitEndEvents(const FString& Path);
	AUTOMATIONCONTROLLER_API static void EmitEntry(const FAutomationExecutionEntry& Entry);
};

/**
 * Interface for AutomationController modules.
 */
class IAutomationControllerModule
	: public IModuleInterface
{
public:

	/**
	 * Gets the automation controller.
	 *
	 * @return a reference to the automation controller.
	 */
	virtual IAutomationControllerManagerRef GetAutomationController( ) = 0;

	/** Init message bus usage. */
	virtual void Init() = 0;

	/** Tick function that will execute enabled tests for different device clusters. */
	virtual void Tick() = 0;

	static IAutomationControllerModule& Get()
	{
		return FModuleManager::GetModuleChecked<IAutomationControllerModule>("AutomationController");
	}
};
