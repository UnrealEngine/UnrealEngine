// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraSimCacheViewport.h"
#include "ShowFlags/EditorShowFlags.h"

#include "AdvancedPreviewScene.h"
#include "ViewModels/NiagaraSimCacheViewModel.h"
#include "SEditorViewportToolBarMenu.h"
#include "NiagaraComponent.h"
#include "NiagaraEditorCommands.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"

#define LOCTEXT_NAMESPACE "SNiagaraSimCacheViewport"

//////////////////////////////////////////////////////////////////////////
// Viewport Client
//////////////////////////////////////////////////////////////////////////


class FNiagaraSimCacheViewportClient : public FEditorViewportClient
{
public:

	FNiagaraSimCacheViewportClient(FAdvancedPreviewScene& InPreviewScene, const TSharedRef<SNiagaraSimCacheViewport>& InNiagaraEditorViewport);

	// FEditorViewportClient interface
	virtual FLinearColor GetBackgroundColor() const override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void Draw(const FViewportDrawContext& DrawContext) override;
	virtual bool ShouldOrbitCamera() const override;
	virtual FSceneView* CalcSceneView(FSceneViewFamily* ViewFamily, const int32 ViewIndex = INDEX_NONE) override;
	virtual bool CanSetWidgetMode(UE::Widget::EWidgetMode NewMode) const override { return false; }
	virtual bool CanCycleWidgetMode() const override { return false; }

	FAdvancedPreviewScene* AdvancedPreviewScene = nullptr;

	TWeakPtr<SNiagaraSimCacheViewport> SimCacheViewportPrt;
};

FNiagaraSimCacheViewportClient::FNiagaraSimCacheViewportClient(FAdvancedPreviewScene& InPreviewScene, const TSharedRef<SNiagaraSimCacheViewport>& InNiagaraEditorViewport):
	FEditorViewportClient(nullptr, &InPreviewScene, StaticCastSharedRef<SEditorViewport>(InNiagaraEditorViewport))
{
	SimCacheViewportPrt = InNiagaraEditorViewport;

	// Setup defaults for the common draw helper.
	DrawHelper.bDrawPivot = false;
	DrawHelper.bDrawWorldBox = false;
	DrawHelper.bDrawKillZ = false;
	DrawHelper.bDrawGrid = true;
	DrawHelper.GridColorAxis = FColor(80,80,80);
	DrawHelper.GridColorMajor = FColor(72,72,72);
	DrawHelper.GridColorMinor = FColor(64,64,64);
	DrawHelper.PerspectiveGridSize = UE_OLD_HALF_WORLD_MAX1;
	ShowWidget(false);

	FEditorViewportClient::SetViewMode(VMI_Lit);

	EngineShowFlags.AsMutable<FEditorShowFlags>().SetSnap(0);

	OverrideNearClipPlane(1.0f);

	FNiagaraSimCacheViewportClient::SetIsSimulateInEditorViewport(true);
}

FLinearColor FNiagaraSimCacheViewportClient::GetBackgroundColor() const
{
	return FEditorViewportClient::GetBackgroundColor();
}

void FNiagaraSimCacheViewportClient::Tick(float DeltaSeconds)
{
	FEditorViewportClient::Tick(DeltaSeconds);

	// Tick the preview scene world.
	PreviewScene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
}

void FNiagaraSimCacheViewportClient::Draw(const FViewportDrawContext& DrawContext)
{

	FEditorViewportClient::Draw(DrawContext);
}

bool FNiagaraSimCacheViewportClient::ShouldOrbitCamera() const
{
	return bUsingOrbitCamera;
}

FSceneView* FNiagaraSimCacheViewportClient::CalcSceneView(FSceneViewFamily* ViewFamily, const int32 StereoViewIndex)
{
	return FEditorViewportClient::CalcSceneView(ViewFamily, StereoViewIndex);
}

//////////////////////////////////////////////////////////////////////////
// Viewport Widget
//////////////////////////////////////////////////////////////////////////

void SNiagaraSimCacheViewport::Construct(FArguments InArgs)
{
	AdvancedPreviewScene = MakeShareable(new FAdvancedPreviewScene(FPreviewScene::ConstructionValues()));
	AdvancedPreviewScene->SetFloorVisibility(false, true);
	AdvancedPreviewScene->SetEnvironmentVisibility(false, true);
	
	SEditorViewport::Construct(SEditorViewport::FArguments());

	Client->EngineShowFlags.AsMutable<FEditorShowFlags>().SetGrid(false);
}

void SNiagaraSimCacheViewport::AddReferencedObjects(FReferenceCollector& Collector)
{
	if (PreviewComponent)
	{
		Collector.AddReferencedObject(PreviewComponent);
	}
}

void SNiagaraSimCacheViewport::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime,
                                    const float InDeltaTime)
{
	SEditorViewport::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bIsViewTransitioning && !Client->GetViewTransform().IsPlaying())
	{
		if (bShouldActivateOrbitAfterTransitioning)
		{
			SimCacheViewportClient->ToggleOrbitCamera(true);
		}
		bShouldActivateOrbitAfterTransitioning = false;
		bIsViewTransitioning = false;
	}
}

void SNiagaraSimCacheViewport::SetPreviewComponent(UNiagaraComponent* NewPreviewComponent)
{
	if (PreviewComponent != nullptr)
	{
		AdvancedPreviewScene->RemoveComponent(PreviewComponent);
	}
	
	PreviewComponent = NewPreviewComponent;

	if (PreviewComponent != nullptr)
	{
		AdvancedPreviewScene->AddComponent(PreviewComponent, PreviewComponent->GetRelativeTransform());
	}
}

TSharedRef<SEditorViewport> SNiagaraSimCacheViewport::GetViewportWidget()
{
	return SharedThis(this);
}

TSharedPtr<FExtender> SNiagaraSimCacheViewport::GetExtenders() const
{
	TSharedPtr<FExtender> Result(MakeShareable(new FExtender));
	return Result;
}

void SNiagaraSimCacheViewport::OnFloatingButtonClicked()
{
}

TSharedRef<FEditorViewportClient> SNiagaraSimCacheViewport::MakeEditorViewportClient()
{
	SimCacheViewportClient = MakeShareable( new FNiagaraSimCacheViewportClient(*AdvancedPreviewScene.Get(), SharedThis(this)));

	SimCacheViewportClient->SetViewLocation(FVector::ZeroVector);
	SimCacheViewportClient->SetViewRotation(FRotator::ZeroRotator);
	SimCacheViewportClient->SetViewLocationForOrbiting(FVector::ZeroVector);
	SimCacheViewportClient->bSetListenerPosition = false;

	SimCacheViewportClient->SetRealtime(true);
	SimCacheViewportClient->VisibilityDelegate.BindSP(this, &SNiagaraSimCacheViewport::IsVisible);
	// Default to orbit camera for parity with the Niagara editor viewport.
	SimCacheViewportClient->bUsingOrbitCamera = true;
	
	return SimCacheViewportClient.ToSharedRef();
}

TSharedPtr<SWidget> SNiagaraSimCacheViewport::BuildViewportToolbar()
{
	// Registered once and shared by every viewport of this type, matching the system editor's viewport toolbar.
	const FName ViewportToolbarName = "NiagaraSimCacheViewport.ViewportToolbar";
	if (!UToolMenus::Get()->IsMenuRegistered(ViewportToolbarName))
	{
		UToolMenu* const ViewportToolbarMenu = UToolMenus::Get()->RegisterMenu(ViewportToolbarName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);
		ViewportToolbarMenu->StyleName = "ViewportToolbar";
		ViewportToolbarMenu->AddSection("Left");

		FToolMenuSection& RightSection = ViewportToolbarMenu->AddSection("Right");
		RightSection.Alignment = EToolMenuSectionAlign::Last;

		RightSection.AddEntry(UE::UnrealEd::CreateCameraSubmenu(UE::UnrealEd::FViewportCameraMenuOptions().ShowLensControls()));
		UToolMenu* const CameraSubmenu = UToolMenus::Get()->ExtendMenu(UToolMenus::JoinMenuPaths(ViewportToolbarName, "Camera"));
		CameraSubmenu->AddDynamicSection(
			"NiagaraCameraExtensionDynamicSection",
			FNewToolMenuDelegate::CreateLambda(
				[](UToolMenu* InDynamicMenu)
				{
					InDynamicMenu->FindOrAddSection("NavigationOptions", LOCTEXT("NavigationOptionsLabel", "Navigation Options")).AddMenuEntry(FNiagaraEditorCommands::Get().ToggleOrbit);
				}
			)
		);

		// The view modes submenu expects its menu to be registered under the shared view parent first.
		const FName ViewParentMenuName = "UnrealEd.ViewportToolbar.View";
		if (!UToolMenus::Get()->IsMenuRegistered(ViewParentMenuName))
		{
			UToolMenus::Get()->RegisterMenu(ViewParentMenuName);
		}
		UToolMenus::Get()->RegisterMenu(UToolMenus::JoinMenuPaths(ViewportToolbarName, "ViewModes"), ViewParentMenuName);
		RightSection.AddEntry(UE::UnrealEd::CreateViewModesSubmenu());
		RightSection.AddEntry(UE::UnrealEd::CreateDefaultShowSubmenu());
	}

	FToolMenuContext ViewportToolbarContext;
	ViewportToolbarContext.AppendCommandList(GetCommandList());
	UUnrealEdViewportToolbarContext* const ContextObject = NewObject<UUnrealEdViewportToolbarContext>();
	ContextObject->Viewport = SharedThis(this);
	ViewportToolbarContext.AddObject(ContextObject);
	return UToolMenus::Get()->GenerateWidget(ViewportToolbarName, ViewportToolbarContext);
}

EVisibility SNiagaraSimCacheViewport::OnGetViewportContentVisibility() const
{
	return SEditorViewport::OnGetViewportContentVisibility();
}

void SNiagaraSimCacheViewport::ToggleOrbit()
{
	SimCacheViewportClient->ToggleOrbitCamera(!SimCacheViewportClient->bUsingOrbitCamera);
}

bool SNiagaraSimCacheViewport::IsToggleOrbitChecked()
{
	return SimCacheViewportClient->bUsingOrbitCamera;
}

void SNiagaraSimCacheViewport::BindCommands()
{
	SEditorViewport::BindCommands();

	const FNiagaraEditorCommands& Commands = FNiagaraEditorCommands::Get();

	CommandList->MapAction(
		Commands.ToggleOrbit,
		FExecuteAction::CreateSP(this, &SNiagaraSimCacheViewport::ToggleOrbit),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SNiagaraSimCacheViewport::IsToggleOrbitChecked));
}

void SNiagaraSimCacheViewport::OnFocusViewportToSelection()
{
	if (PreviewComponent != nullptr)
	{
		// A focus during a transition finds orbit already turned off, so keep the state saved by the first.
		if (!bIsViewTransitioning)
		{
			bShouldActivateOrbitAfterTransitioning = SimCacheViewportClient->ShouldOrbitCamera();
		}
		Client->FocusViewportOnBox(PreviewComponent->Bounds.GetBox());
		bIsViewTransitioning = true;
	}
}

bool SNiagaraSimCacheViewport::IsVisible() const
{
	return SEditorViewport::IsVisible();
}

#undef LOCTEXT_NAMESPACE
