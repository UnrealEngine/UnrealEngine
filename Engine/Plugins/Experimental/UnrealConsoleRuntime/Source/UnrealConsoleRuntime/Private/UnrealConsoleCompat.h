// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat layer for Unreal Console (lane uc, CON-4; Engine/Extras/UE59/ports/uc.md lists this file).
// UC's files are FN Main / UE6 code; on 5.9 they build against Release-5.8's engine until the engine layers they need land.
// Each macro defaults to what the tree provides, so a layer whose engine part has not landed compiles out cleanly and lanes
// can merge in any order. Remove a macro once its layer is in (console-ai.md 4.0).

#pragma once

// UE6's ToolsetCore (IToolsetProvider) and ToolsetRegistryEditor modules: set by UnrealConsoleRuntime.Build.cs from the
// tree (MCP-1 and MCP-3 bring them at the UE6 pin). 0 = 5.8's single ToolsetRegistry module and 5.8's MCP server API
// (FModelContextProtocolServer::IsServerRunning(), no GetPort()).
#ifndef UC_WITH_TOOLSETCORE
	#define UC_WITH_TOOLSETCORE 0
#endif

// FConfigCacheIni::ForEachValueInSection arrived with FN 58021936 (a config refactor 5.9 does not port): 0 walks the section.
#ifndef UE59_COMPAT_HAS_FOREACHVALUEINSECTION
	#define UE59_COMPAT_HAS_FOREACHVALUEINSECTION 0
#endif

// UWorld::CreateWorld's sixth parameter: ERHIFeatureLevel::Type in 5.8, EShaderPlatform in UE6.
#ifndef UE59_COMPAT_CREATEWORLD_FEATURELEVEL
	#define UE59_COMPAT_CREATEWORLD_FEATURELEVEL 1
#endif

// UE6's editor-provider interfaces (IEditorSelectionProvider and the rest, UE6 55522778/55615820): 5.8 has none, so the
// minimal engine registers nothing (FN 59603420's EditorProviderRegistration/UnrealEdEditorProviders are not ported).
#ifndef UC_WITH_EDITOR_PROVIDERS
	#define UC_WITH_EDITOR_PROVIDERS 0
#endif

// IPythonScriptPlugin::OnResolveMissingUnrealName (FN 59569165): set by UnrealConsoleRuntime.Build.cs when the tree's
// PythonScriptPlugin has it (PY-5 copies the plugin at the UE6 pin).
#ifndef UC_WITH_PY_RESOLVER
	#define UC_WITH_PY_RESOLVER 0
#endif

// Rendering on demand (FN 59712606) needs late shader registration in RenderCore (FN 59298940, 59712838; render lane,
// CON-11): set by UnrealConsoleRuntime.Build.cs when RenderCore/Private/LateShaderRegistration.h exists. 0 = EnsureRendering
// reports it unavailable.
#ifndef UC_WITH_RENDERING
	#define UC_WITH_RENDERING 0
#endif

// IPythonScriptPlugin::ReportUnresolvedMakeBreakFunctions (FN 59829199): set by UnrealConsoleRuntime.Build.cs from the tree.
#ifndef UC_WITH_PY_MAKEBREAK_REPORT
	#define UC_WITH_PY_MAKEBREAK_REPORT 0
#endif
