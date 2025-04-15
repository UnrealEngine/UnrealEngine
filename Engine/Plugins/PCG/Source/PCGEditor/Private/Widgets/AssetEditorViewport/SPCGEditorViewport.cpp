// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/AssetEditorViewport/SPCGEditorViewport.h"

#include "AdvancedPreviewScene.h"
#include "AssetViewerSettings.h"
#include "EditorViewportClient.h"

namespace PCGEditorViewportConstants
{
	const FVector DefaultViewLocation = FVector::ZeroVector;
	const float DefaultOrbitDistance = 500.0f;
}

class FPCGEditorViewportClient : public FEditorViewportClient
{
public:
	FPCGEditorViewportClient(const TSharedRef<SPCGEditorViewport>& InAssetEditorViewport);

	//~ Begin FViewportClient Interface
	virtual bool InputKey(const FInputKeyEventArgs& EventArgs) override;
	virtual bool InputAxis(const FInputKeyEventArgs& Args) override;
	//~ End FViewportClient Interface

	//~ Begin FEditorViewportClient Interface
	virtual FLinearColor GetBackgroundColor() const override;
	virtual void Tick(float DeltaSeconds) override;
	//~ End FEditorViewportClient Interface

	FAdvancedPreviewScene* GetPreviewScene() { return Scene.Get(); }
	FAdvancedPreviewScene* ResetScene();

private:
	TSharedPtr<FAdvancedPreviewScene> Scene = nullptr;
};

FPCGEditorViewportClient::FPCGEditorViewportClient(const TSharedRef<SPCGEditorViewport>& InAssetEditorViewport)
	: FEditorViewportClient(nullptr, nullptr, StaticCastSharedRef<SEditorViewport>(InAssetEditorViewport))
{
	ResetScene();

	bUsesDrawHelper = true;

	// Setup defaults for the common draw helper.
	DrawHelper.bDrawPivot = false;
	DrawHelper.bDrawWorldBox = false;
	DrawHelper.bDrawKillZ = false;
	DrawHelper.bDrawGrid = true;
	DrawHelper.GridColorAxis = FColor(80, 80, 80);
	DrawHelper.GridColorMajor = FColor(72, 72, 72);
	DrawHelper.GridColorMinor = FColor(64, 64, 64);
	DrawHelper.PerspectiveGridSize = HALF_WORLD_MAX1;

	EngineShowFlags.DisableAdvancedFeatures();
	EngineShowFlags.SetSnap(0);
	EngineShowFlags.SetSeparateTranslucency(true);
}

bool FPCGEditorViewportClient::InputKey(const FInputKeyEventArgs& Args)
{
	if (!Scene.IsValid())
	{
		return true;
	}

	bool bHandled = FEditorViewportClient::InputKey(Args);
	bHandled |= InputTakeScreenshot(Args.Viewport, Args.Key, Args.Event);
	bHandled |= Scene->HandleInputKey(Args);

	return bHandled;
}

bool FPCGEditorViewportClient::InputAxis(const FInputKeyEventArgs& Args)
{
	if (!Scene.IsValid())
	{
		return true;
	}

	bool bResult = true;

	if (!bDisableInput)
	{
		bResult = Scene->HandleViewportInput(Args.Viewport, Args.InputDevice, Args.Key, Args.AmountDepressed, Args.DeltaTime, Args.NumSamples, Args.IsGamepad());

		if (bResult)
		{
			Invalidate();
		}
		else
		{
			bResult = FEditorViewportClient::InputAxis(Args);
		}
	}

	return bResult;
}

FLinearColor FPCGEditorViewportClient::GetBackgroundColor() const
{
	return Scene.IsValid() ? Scene->GetBackgroundColor() : FColor(64, 64, 64);
}

void FPCGEditorViewportClient::Tick(float DeltaSeconds)
{
	FEditorViewportClient::Tick(DeltaSeconds);

	if (!GIntraFrameDebuggingGameThread && Scene.IsValid() && Scene->GetWorld())
	{
		Scene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
	}
}

FAdvancedPreviewScene* FPCGEditorViewportClient::ResetScene()
{
	Scene = MakeShareable(new FAdvancedPreviewScene(FPreviewScene::ConstructionValues()));
	PreviewScene = Scene.Get();

	// Restore last used feature level.
	if (UWorld* World = Scene->GetWorld())
	{
		World->ChangeFeatureLevel(GWorld->GetFeatureLevel());
	}

	UAssetViewerSettings* Settings = UAssetViewerSettings::Get();
	const int32 ProfileIndex = Scene->GetCurrentProfileIndex();

	if (Settings && Settings->Profiles.IsValidIndex(ProfileIndex))
	{
		Scene->SetEnvironmentVisibility(Settings->Profiles[ProfileIndex].bShowEnvironment, true);
	}

	return Scene.Get();
}

SPCGEditorViewport::~SPCGEditorViewport()
{
	if (EditorViewportClient.IsValid())
	{
		EditorViewportClient->Viewport = nullptr;
	}

	ReleaseManagedResources();
}

void SPCGEditorViewport::Construct(const FArguments& InArgs)
{
	SEditorViewport::Construct(SEditorViewport::FArguments());
}

void SPCGEditorViewport::SetupScene(const TArray<UObject*>& InResources, const FPCGSetupSceneFunc& SetupFunc)
{
	ResetScene();

	if (!ensure(EditorViewportClient.IsValid()))
	{
		return;
	}

	FAdvancedPreviewScene* Scene = EditorViewportClient->GetPreviewScene();
	FVector ViewLocation = PCGEditorViewportConstants::DefaultViewLocation;
	float OrbitDistance = PCGEditorViewportConstants::DefaultOrbitDistance;

	if (Scene && SetupFunc.IsSet())
	{
		SetupFunc(Scene, InResources, ViewLocation, OrbitDistance, ManagedResources);
	}

	EditorViewportClient->SetViewLocation(ViewLocation);
	EditorViewportClient->SetViewLocationForOrbiting(ViewLocation, OrbitDistance);
	EditorViewportClient->Invalidate();
}

void SPCGEditorViewport::ResetScene()
{
	ReleaseManagedResources();
	
	if (!ensure(EditorViewportClient.IsValid()))
	{
		return;
	}

	EditorViewportClient->ResetScene();
	EditorViewportClient->SetViewLocation(PCGEditorViewportConstants::DefaultViewLocation);
	EditorViewportClient->SetViewLocationForOrbiting(PCGEditorViewportConstants::DefaultViewLocation, PCGEditorViewportConstants::DefaultOrbitDistance);
	EditorViewportClient->Invalidate();
}

TSharedRef<FEditorViewportClient> SPCGEditorViewport::MakeEditorViewportClient()
{
	EditorViewportClient = MakeShareable(new FPCGEditorViewportClient(SharedThis(this)));
	EditorViewportClient->SetViewLocation(PCGEditorViewportConstants::DefaultViewLocation);
	EditorViewportClient->SetViewRotation(FRotator(-25.0f, -135.0f, 0.0f));
	EditorViewportClient->SetViewLocationForOrbiting(PCGEditorViewportConstants::DefaultViewLocation, PCGEditorViewportConstants::DefaultOrbitDistance);
	EditorViewportClient->bSetListenerPosition = false;
	EditorViewportClient->EngineShowFlags.EnableAdvancedFeatures();
	EditorViewportClient->EngineShowFlags.SetGrid(false);
	EditorViewportClient->EngineShowFlags.SetLighting(true);
	EditorViewportClient->EngineShowFlags.SetIndirectLightingCache(true);
	EditorViewportClient->EngineShowFlags.SetPostProcessing(true);
	EditorViewportClient->Invalidate();

	return EditorViewportClient.ToSharedRef();
}

void SPCGEditorViewport::ReleaseManagedResources()
{
	ManagedResources.Empty();
}

void SPCGEditorViewport::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(ManagedResources);
}
