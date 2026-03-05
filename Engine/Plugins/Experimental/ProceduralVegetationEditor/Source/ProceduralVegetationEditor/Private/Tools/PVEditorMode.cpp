// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorMode.h"

#include "AssetEditorModeManager.h"
#include "ContextObjectStore.h"

#include "BaseGizmos/GizmoElementShared.h"
#include "BaseGizmos/TransformGizmoUtil.h"

#include "Contexts/PVToolContext.h"

#include "Snapping/ModelingSceneSnappingManager.h"

#include "Tools/EdModeInteractiveToolsContext.h"

#define LOCTEXT_NAMESPACE "PVEditorMode"

const FEditorModeID UPVEditorMode::EM_PVEditorModeId = TEXT("PVEditorModeId");

UPVEditorMode::UPVEditorMode()
{
	Info = FEditorModeInfo(
		EM_PVEditorModeId,
		LOCTEXT("PVEditorModeName", "PV Editor Mode"),
		FSlateIcon(),
		false);
}

void UPVEditorMode::Enter()
{
	Super::Enter();

	const TObjectPtr<UEditorInteractiveToolsContext> ToolsContext = GetInteractiveToolsContext();

	ToolRegistry = MakeUnique<FPVToolsRegistry>(ToolsContext);
	ToolRegistry->RegisterTools();

	UE::TransformGizmoUtil::RegisterTransformGizmoContextObject(ToolsContext);

	ToolsContext->SetForceCombinedGizmoMode(true);

	const TObjectPtr<UContextObjectStore> ContextObjectStore = ToolsContext->ContextObjectStore;

	const TObjectPtr<UPVToolContextObject> PVToolContextObject = NewObject<UPVToolContextObject>(ToolsContext);
	ContextObjectStore->AddContextObject(PVToolContextObject);
}

void UPVEditorMode::Exit()
{
	const TObjectPtr<UEditorInteractiveToolsContext> ToolsContext = GetInteractiveToolsContext();

	ToolRegistry->UnregisterTools();
	ToolRegistry.Reset();

	const TObjectPtr<UContextObjectStore> ContextObjectStore = ToolsContext->ContextObjectStore;
	ContextObjectStore->Shutdown();

	Super::Exit();
}

#undef LOCTEXT_NAMESPACE
