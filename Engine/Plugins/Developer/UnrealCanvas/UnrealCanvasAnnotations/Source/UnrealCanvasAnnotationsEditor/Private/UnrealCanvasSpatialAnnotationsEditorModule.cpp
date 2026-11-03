// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationsEditorModule.h"

#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Misc/CoreDelegates.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "Engine/World.h"
#include "UObject/ObjectSaveContext.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "PropertyEditorModule.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "UnrealCanvasSpatialAnnotationEditorSubsystem.h"
#include "UnrealCanvasSpatialAnnotationTools.h"
#include "UnrealCanvasSpatialAnnotationToolset.h"
#include "UnrealCanvasSpatialAnnotationViewportUI.h"
#include "UnrealCanvasSpatialAnnotationLabels.h"
#include "UnrealCanvasSpatialAnnotationActorDetails.h"
#include "UnrealCanvasSpatialAnnotationActor.h"
#include "UnrealCanvasSpatialAnnotationOps.h"
#include "UnrealCanvasProxyTypes.h"
#include "UnrealCanvasSpatialAnnotationsSettings.h"

#include "SceneCaptureService.h"
#include "UnrealCanvasGBufferCapture.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogUnrealCanvasSpatialAnnotations, Log, All);

namespace
{
	constexpr double GAnnotationGatherIntervalSec = 0.1;
}

void FUnrealCanvasSpatialAnnotationsEditorModule::StartupModule()
{
	UnrealCanvasSpatialAnnotation::RegisterViewportToolbar();
	UnrealCanvasSpatialAnnotation::RegisterLabelDrawing();

	GatherTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FUnrealCanvasSpatialAnnotationsEditorModule::TickGather), 0.0f);

	// Transient annotations must survive a level save without appearing in it, so they are lifted off
	// their owners for the duration of one. External (One File Per Actor) saves never reach the world
	// delegates, so both pairs are needed to cover a World Partition level.
	OnPreSaveWorldHandle = FEditorDelegates::PreSaveWorldWithContext.AddLambda(
		[](UWorld* World, FObjectPreSaveContext) { UnrealCanvasSpatialAnnotation::ScrubTransientAnnotationsForSave(World); });
	OnPostSaveWorldHandle = FEditorDelegates::PostSaveWorldWithContext.AddLambda(
		[](UWorld*, FObjectPostSaveContext) { UnrealCanvasSpatialAnnotation::RestoreTransientAnnotationsAfterSave(); });
	OnPreSaveExternalActorsHandle = FEditorDelegates::PreSaveExternalActors.AddStatic(
		&UnrealCanvasSpatialAnnotation::ScrubTransientAnnotationsForSave);
	OnPostSaveExternalActorsHandle = FEditorDelegates::PostSaveExternalActors.AddLambda(
		[](UWorld*) { UnrealCanvasSpatialAnnotation::RestoreTransientAnnotationsAfterSave(); });

	OnEngineInitCompleteHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddRaw(
		this, &FUnrealCanvasSpatialAnnotationsEditorModule::LateStartup);
	if (GIsRunning)
	{
		LateStartup();
	}
}

void FUnrealCanvasSpatialAnnotationsEditorModule::LateStartup()
{
	const bool bIsLastChance = GIsRunning;

	// A full editor creates its level editor after this point; an app without a level never does.
	if (!bHasLevelEditor && !OnLevelEditorCreatedHandle.IsValid())
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
		if (LevelEditorModule.GetFirstLevelEditor().IsValid())
		{
			bHasLevelEditor = true;
		}
		else
		{
			OnLevelEditorCreatedHandle = LevelEditorModule.OnLevelEditorCreated().AddRaw(
				this, &FUnrealCanvasSpatialAnnotationsEditorModule::HandleLevelEditorCreated);
		}
	}

	if (!bMcpToolsRegistered && FModuleManager::Get().IsModuleLoaded(TEXT("ModelContextProtocol")))
	{
		IModelContextProtocolModule& MCP = IModelContextProtocolModule::GetChecked();
		RegisterTools();
		OnRefreshToolsHandle = MCP.OnRefreshTools().AddRaw(
			this, &FUnrealCanvasSpatialAnnotationsEditorModule::RegisterTools);
		bMcpToolsRegistered = true;
	}
	else if (!bMcpToolsRegistered && bIsLastChance)
	{
		UE_LOGF(LogUnrealCanvasSpatialAnnotations, Warning, "[UnrealCanvasAnnotations] ModelContextProtocol module not available; 3D annotation tools not registered.");
	}

	RegisterToolset(bIsLastChance);

	// Below runs exactly once; it waits on no other module's registration.
	if (bLateStartupDone)
	{
		return;
	}
	bLateStartupDone = true;

	// Slate does not exist at StartupModule, so the label click handler is installed here.
	UnrealCanvasSpatialAnnotation::RegisterLabelClickHandling();

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	PropertyEditor.RegisterCustomClassLayout(
		AUnrealCanvasSpatialAnnotationActor::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FUnrealCanvasSpatialAnnotationActorDetails::MakeInstance));
	PropertyEditor.NotifyCustomizationModuleChanged();
}

void FUnrealCanvasSpatialAnnotationsEditorModule::RegisterTools()
{
	IModelContextProtocolModule& MCP = IModelContextProtocolModule::GetChecked();

	for (const TSharedRef<IModelContextProtocolTool>& Tool : RegisteredTools)
	{
		MCP.RemoveTool(Tool);
	}
	RegisteredTools.Reset();
	// An app without a level (UnrealCanvasApp) leaves them to the editor it sends level work to.
	if (!bHasLevelEditor)
	{
		return;
	}
	RegisteredTools = {
		MakeShared<FUnrealCanvasPlaceAnnotationTool>(),
		MakeShared<FUnrealCanvasListAnnotationsTool>(),
		MakeShared<FUnrealCanvasUpdateAnnotationTool>(),
		MakeShared<FUnrealCanvasRemoveAnnotationTool>(),
		MakeShared<FUnrealCanvasRemoveSelectedAnnotationsTool>(),
		MakeShared<FUnrealCanvasGatherVisibleAnnotationsTool>(),
		MakeShared<FUnrealCanvasIsolateAnnotationGroupTool>(),
		MakeShared<FUnrealCanvasShowAllAnnotationGroupsTool>(),
		MakeShared<FUnrealCanvasSetVisibleAnnotationGroupsTool>(),
	};
	for (const TSharedRef<IModelContextProtocolTool>& Tool : RegisteredTools)
	{
		MCP.AddTool(Tool);
	}
	UE_LOGF(LogUnrealCanvasSpatialAnnotations, Log, "[UnrealCanvasAnnotations] Registered %d 3D annotation MCP tools.", RegisteredTools.Num());
}

void FUnrealCanvasSpatialAnnotationsEditorModule::HandleLevelEditorCreated(TSharedPtr<ILevelEditor> /*LevelEditor*/)
{
	bHasLevelEditor = true;
	FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor")).OnLevelEditorCreated().Remove(OnLevelEditorCreatedHandle);
	OnLevelEditorCreatedHandle.Reset();
	if (bMcpToolsRegistered)
	{
		RegisterTools();
	}
	RegisterToolset(/*bIsLastChance*/ true);
}

void FUnrealCanvasSpatialAnnotationsEditorModule::RegisterToolset(bool bIsLastChance)
{
	// The MCP server also serves every ToolsetRegistry toolset, so an app without a level would get
	// the annotation tools through this route and run them on its own empty world.
	if (!bHasLevelEditor || bToolsetRegistered)
	{
		return;
	}

	// Registers with whichever toolset registrar appears, so it needs no module loaded first.
	if (!SubsystemToolsetRegistration)
	{
		SubsystemToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(UUnrealCanvasSpatialAnnotationEditorSubsystem::StaticClass());
	}

	// The in-editor assistant discovers tools via ToolsetRegistry, not the MCP registry.
	// Load rather than test: the Build.cs dependency links the module but does not start it, so
	// IsModuleLoaded here could skip registration for good.
	if (FModuleManager::Get().LoadModule(TEXT("ToolsetRegistry")))
	{
		UToolsetRegistry::RegisterToolsetClass(UUnrealCanvasSpatialAnnotationToolset::StaticClass());
		bToolsetRegistered = true;
	}
	else if (bIsLastChance)
	{
		UE_LOGF(LogUnrealCanvasSpatialAnnotations, Warning, "[UnrealCanvasAnnotations] ToolsetRegistry module not available; 3D annotation toolset not registered.");
	}
}

bool FUnrealCanvasSpatialAnnotationsEditorModule::TickGather(float /*DeltaTime*/)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UnrealCanvasAnnotationTickGather);
	SCOPE_CYCLE_COUNTER(STAT_UnrealCanvasAnnotationTickGather);

	if (!GEditor)
	{
		return true;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		return true;
	}

	UnrealCanvasSpatialAnnotation::ReconcileAbandonedSaveScrub();

	FSceneCaptureService& CaptureService = FSceneCaptureService::Get();

	CaptureService.SetCaptureStage(static_cast<EUnrealCanvasCaptureStage>(
		FMath::Clamp<uint8>(static_cast<uint8>(GetDefault<UUnrealCanvasSpatialAnnotationsSettings>()->CaptureStage), 0, 2)));

	// Collect once per tick and reuse the list for every op below.
	TArray<UUnrealCanvasSpatialAnnotationComponent*> AnnotationComponents;
	UnrealCanvasSpatialAnnotation::CollectAnnotations(World, AnnotationComponents);
	SET_DWORD_STAT(STAT_UnrealCanvasAnnotationsFound, AnnotationComponents.Num());

	UnrealCanvasSpatialAnnotation::EnsureObjectIdsAssigned(AnnotationComponents);
	UnrealCanvasSpatialAnnotation::EnsureStencilIdsAssigned(AnnotationComponents);
	UnrealCanvasSpatialAnnotation::RefreshTransientAnnotationCount(AnnotationComponents);

	TArray<FUnrealCanvasProxyInstance> Proxies;
	UnrealCanvasSpatialAnnotation::CollectProxyInstances(AnnotationComponents, Proxies, /*bShowInViewport*/ false);
	CaptureService.SetProxyInstances(Proxies);

	TArray<FUnrealCanvasStencilColorEntry> AnnotationColorMap;
	UnrealCanvasSpatialAnnotation::BuildAnnotationStencilColorMap(AnnotationComponents, AnnotationColorMap);
	CaptureService.SetAnnotationColorMap(AnnotationColorMap);
	CaptureService.SetStencilColorMap(AnnotationColorMap);

	// Proxies count too: they are rastered into the matte, so gating on stencil groups alone left a
	// proxy-only level with no matte. CustomDepth still has to be on either way -- the matte pass
	// bails without the CustomStencil/CustomDepth textures, proxies or not.
	const bool bHaveStencil = AnnotationColorMap.Num() > 0;
	const bool bHaveMatte   = bHaveStencil || Proxies.Num() > 0;
	// This client's declared demand, not a shared flag. r.CustomDepth follows from the gate.
	using ECaptureGate = FSceneCaptureService::ECaptureGate;
	const auto Overlay = FSceneCaptureService::ECaptureClient::EditorOverlay;
	CaptureService.SetClientGate(Overlay, ECaptureGate::Stencil,    bHaveMatte);
	CaptureService.SetClientGate(Overlay, ECaptureGate::StencilIds, bHaveStencil);

	const bool bHaveAnnotations = (Proxies.Num() > 0 || AnnotationColorMap.Num() > 0);
	const bool bHaveContent     = (Proxies.Num() > 0 || bHaveMatte);
	if (bHaveContent && !bCaptureRefHeld)
	{
		bCaptureRefHeld = true;
		CaptureService.AddCaptureRef(FSceneCaptureService::ECaptureClient::EditorOverlay);
	}
	else if (!bHaveContent && bCaptureRefHeld)
	{
		bCaptureRefHeld = false;
		CaptureService.ReleaseCaptureRef(FSceneCaptureService::ECaptureClient::EditorOverlay);
	}

	if (bHaveAnnotations && !bDisplayAutoStarted)
	{
		bDisplayAutoStarted = true;
		CaptureService.SetShowAnnotationsInViewport(true);
	}
	else if (!bHaveAnnotations && bDisplayAutoStarted)
	{
		bDisplayAutoStarted = false;
		CaptureService.SetShowAnnotationsInViewport(false);
	}

	const bool bWantContinuousRedraw = bHaveContent
		&& (UnrealCanvasSpatialAnnotation::AreLabelsVisible() || CaptureService.IsShowAnnotationsInViewport());
	{
		FLevelEditorViewportClient* ChosenViewportClient = nullptr;
		if (FLevelEditorViewportClient* Active = GCurrentLevelEditingViewportClient;
			Active && Active->IsPerspective() && Active->Viewport)
		{
			ChosenViewportClient = Active;
		}
		TArray<FViewport*> OverlayViewports;
		for (FLevelEditorViewportClient* ViewportClient : GEditor->GetLevelViewportClients())
		{
			if (!ViewportClient || !ViewportClient->IsPerspective() || !ViewportClient->Viewport)
			{
				continue;
			}
			OverlayViewports.Add(ViewportClient->Viewport);
			if (!ChosenViewportClient)
			{
				ChosenViewportClient = ViewportClient;
			}
			if (bWantContinuousRedraw && !ViewportClient->IsRealtime())
			{
				ViewportClient->Invalidate(/*bInvalidateChildViews*/ false, /*bInvalidateHitProxies*/ false);
			}
		}
		// Clear a stale (possibly freed) FViewport* when no perspective viewport qualifies,
		// rather than leaving the previously-cached target set (mirrors the streamer's Start path).
		CaptureService.SetTargetViewport(ChosenViewportClient ? ChosenViewportClient->Viewport : nullptr);
		CaptureService.SetOverlayViewports(OverlayViewports);
	}

	const double Now = FPlatformTime::Seconds();
	if (Now - LastGatherTime >= GAnnotationGatherIntervalSec)
	{
		LastGatherTime = Now;
		const FString Json = UnrealCanvasSpatialAnnotation::GatherVisibleAnnotationsJson(World, AnnotationComponents);
		const FTCHARToUTF8 Utf8(*Json);
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Utf8.Length());
		if (Utf8.Length() > 0)
		{
			FMemory::Memcpy(Bytes.GetData(), Utf8.Get(), Utf8.Length());
		}
		CaptureService.SetAnnotationJson(Bytes);
	}
	return true;
}

void FUnrealCanvasSpatialAnnotationsEditorModule::ShutdownModule()
{
	if (GatherTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GatherTickerHandle);
		GatherTickerHandle.Reset();
	}
	if (bDisplayAutoStarted)
	{
		bDisplayAutoStarted = false;
		FSceneCaptureService::Get().SetShowAnnotationsInViewport(false);
	}
	if (bCaptureRefHeld)
	{
		bCaptureRefHeld = false;
		FSceneCaptureService::Get().ReleaseCaptureRef(FSceneCaptureService::ECaptureClient::EditorOverlay);
	}
	if (OnEngineInitCompleteHandle.IsValid())
	{
		FCoreDelegates::OnFEngineLoopInitComplete.Remove(OnEngineInitCompleteHandle);
		OnEngineInitCompleteHandle.Reset();
	}
	if (OnLevelEditorCreatedHandle.IsValid())
	{
		if (FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
		{
			LevelEditorModule->OnLevelEditorCreated().Remove(OnLevelEditorCreatedHandle);
		}
		OnLevelEditorCreatedHandle.Reset();
	}
	if (OnPreSaveWorldHandle.IsValid())
	{
		FEditorDelegates::PreSaveWorldWithContext.Remove(OnPreSaveWorldHandle);
		OnPreSaveWorldHandle.Reset();
	}
	if (OnPostSaveWorldHandle.IsValid())
	{
		FEditorDelegates::PostSaveWorldWithContext.Remove(OnPostSaveWorldHandle);
		OnPostSaveWorldHandle.Reset();
	}
	if (OnPreSaveExternalActorsHandle.IsValid())
	{
		FEditorDelegates::PreSaveExternalActors.Remove(OnPreSaveExternalActorsHandle);
		OnPreSaveExternalActorsHandle.Reset();
	}
	if (OnPostSaveExternalActorsHandle.IsValid())
	{
		FEditorDelegates::PostSaveExternalActors.Remove(OnPostSaveExternalActorsHandle);
		OnPostSaveExternalActorsHandle.Reset();
	}

	UnrealCanvasSpatialAnnotation::ShutdownViewportToolbar();
	UnrealCanvasSpatialAnnotation::UnregisterLabelDrawing();

	if (FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")) && UObjectInitialized() && !IsEngineExitRequested())
	{
		FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		PropertyEditor.UnregisterCustomClassLayout(AUnrealCanvasSpatialAnnotationActor::StaticClass()->GetFName());
	}
	bLateStartupDone = false;

	if (FModuleManager::Get().IsModuleLoaded(TEXT("ModelContextProtocol")))
	{
		IModelContextProtocolModule& MCP = IModelContextProtocolModule::GetChecked();
		if (OnRefreshToolsHandle.IsValid())
		{
			MCP.OnRefreshTools().Remove(OnRefreshToolsHandle);
			OnRefreshToolsHandle.Reset();
		}
		for (const TSharedRef<IModelContextProtocolTool>& Tool : RegisteredTools)
		{
			MCP.RemoveTool(Tool);
		}
	}
	RegisteredTools.Reset();
	bMcpToolsRegistered = false;

	SubsystemToolsetRegistration.Reset();

	// Gated on bToolsetRegistered so we only undo a registration we actually made.
	if (bToolsetRegistered && FModuleManager::Get().IsModuleLoaded(TEXT("ToolsetRegistry"))
		&& UObjectInitialized() && !IsEngineExitRequested())
	{
		UToolsetRegistry::UnregisterToolsetClass(UUnrealCanvasSpatialAnnotationToolset::StaticClass());
	}
	bToolsetRegistered = false;
}

IMPLEMENT_MODULE(FUnrealCanvasSpatialAnnotationsEditorModule, UnrealCanvasAnnotationsEditor)
