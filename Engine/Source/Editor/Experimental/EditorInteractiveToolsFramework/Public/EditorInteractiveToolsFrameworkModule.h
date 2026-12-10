// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

class SDockTab;

class FEditorInteractiveToolsFrameworkGlobals
{
public:
	// This is the key returned by AddComponentTargetFactory() for the FStaticMeshComponentTargetFactory
	// registered at PostEngineInit. Use this key to find/remove that module registration if you need to.
	static UE_API int32 RegisteredStaticMeshTargetFactoryKey;
};

class FEditorInteractiveToolsFrameworkModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:

	// --- TRS Gizmo CVar management (from EditorTRSGizmoModule) ---

	static void OnUsesNewTRSGizmosChanged(bool bInUsesNewTRSGizmos);
	void OnPostEngineInit();

	// Registers types that depend on the UnrealEd-side IEditorInteractionEditorAccess (the UnrealEd
	// FStaticMeshComponentTargetFactory and the editor typed-element relative-transform interfaces). The
	// provider is registered during UEditorEngine::Init, after this module loads, so this is deferred to
	// PostEngineInit.
	void RegisterEditorProviderDependentTypes();

	FDelegateHandle TRSGizmoChangeDelegate;

	// --- Settings UI (from EditorTRSGizmoSettingsModule) ---

	void RegisterConsoleCommands();
	void UnregisterConsoleCommands();
	void RegisterCustomizations();
	void UnregisterCustomizations();
	void RegisterTabs();
	void UnregisterTabs();

	void ExecuteShowSettings(const TArray<FString>& InArgs);
	void ExecuteShowGizmoTree(const TArray<FString>& InArgs);

	static const FLazyName GizmoSettingsTabId;
	static const FLazyName GizmoTreeTabId;

	TArray<IConsoleObject*> ConsoleCommands;
	TWeakPtr<SDockTab> WeakGizmoSettingsTab;
	TWeakPtr<SDockTab> WeakGizmoTreeTab;
};

#undef UE_API
