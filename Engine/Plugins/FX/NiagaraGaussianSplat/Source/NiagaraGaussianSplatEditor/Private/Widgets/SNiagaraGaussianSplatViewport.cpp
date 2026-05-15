// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNiagaraGaussianSplatViewport.h"

#include "Engine/World.h"
#include "Toolkit/NiagaraGaussianSplatToolkit.h"
#include "ViewModels/NiagaraGaussianSplatViewModel.h"
#include "NiagaraComponent.h"
#include "NiagaraEditorCommands.h"
#include "GaussianSplatComponent.h"

#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "AdvancedPreviewScene.h"
#include "AdvancedPreviewSceneMenus.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "SNiagaraGaussianSplatViewportPrivate"

namespace NiagaraGaussianSplatViewportPrivate
{
	void ExtendCameraSubmenu(FName InCameraOptionsSubmenuName)
	{
		UToolMenu* const Submenu = UToolMenus::Get()->ExtendMenu(InCameraOptionsSubmenuName);

		Submenu->AddDynamicSection(
			"EditorCameraExtensionDynamicSection",
			FNewToolMenuDelegate::CreateLambda(
				[](UToolMenu* InDynamicMenu)
				{
					FToolMenuSection& PositioningSection = InDynamicMenu->FindOrAddSection("NavigationOptions", LOCTEXT("NavigationOptionsLabel", "Navigation Options"));
					PositioningSection.AddMenuEntry(FNiagaraEditorCommands::Get().ToggleOrbit);
				}
			)
		);
	}
} // namespace NiagaraGaussianSplatViewportPrivate

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FNiagaraGaussianSplatViewportClient : public FEditorViewportClient
{
public:
	FNiagaraGaussianSplatViewportClient(FAdvancedPreviewScene& InPreviewScene, const TSharedRef<SNiagaraGaussianSplatViewport>& InNiagaraEditorViewport)
		: FEditorViewportClient(nullptr, &InPreviewScene, StaticCastSharedRef<SEditorViewport>(InNiagaraEditorViewport))
	{
		GaussianSplatViewportPrt = InNiagaraEditorViewport;

		// Setup defaults for the common draw helper.
		DrawHelper.bDrawPivot = false;
		DrawHelper.bDrawWorldBox = false;
		DrawHelper.bDrawKillZ = false;
		DrawHelper.bDrawGrid = true;
		DrawHelper.GridColorAxis = FColor(80, 80, 80);
		DrawHelper.GridColorMajor = FColor(72, 72, 72);
		DrawHelper.GridColorMinor = FColor(64, 64, 64);
		DrawHelper.PerspectiveGridSize = UE_OLD_HALF_WORLD_MAX1;
		ShowWidget(false);

		FEditorViewportClient::SetViewMode(VMI_Lit);

		EngineShowFlags.SetSnap(0);
		EngineShowFlags.SetEyeAdaptation(false);
		ExposureSettings.bFixed = true;
		ExposureSettings.FixedEV100 = 1.0f;

		OverrideNearClipPlane(1.0f);

		FNiagaraGaussianSplatViewportClient::SetIsSimulateInEditorViewport(true);
	}

	// FEditorViewportClient interface
	virtual FLinearColor GetBackgroundColor() const override
	{
		return FLinearColor::Black;
	}

	virtual void Tick(float DeltaSeconds) override
	{
		FEditorViewportClient::Tick(DeltaSeconds);
		PreviewScene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
	}

	//virtual void Draw(FViewport* Viewport, FCanvas* Canvas) override;

	virtual bool ShouldOrbitCamera() const override
	{
		return bUsingOrbitCamera;
	}

	//virtual FSceneView* CalcSceneView(FSceneViewFamily* ViewFamily, const int32 ViewIndex = INDEX_NONE) override;

	virtual bool CanSetWidgetMode(UE::Widget::EWidgetMode NewMode) const override
	{
		return false;
	}

	virtual bool CanCycleWidgetMode() const override
	{
		return false;
	}

	FAdvancedPreviewScene* AdvancedPreviewScene = nullptr;

	TWeakPtr<SNiagaraGaussianSplatViewport> GaussianSplatViewportPrt;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SNiagaraGaussianSplatViewport::Construct(FArguments InArgs, TSharedPtr<FNiagaraGaussianSplatViewModel> InViewModel)
{
	check(InViewModel.IsValid());

	ViewModel = InViewModel;

	AdvancedPreviewScene = MakeShareable(new FAdvancedPreviewScene(FPreviewScene::ConstructionValues()));
	AdvancedPreviewScene->SetFloorVisibility(false, true);
	AdvancedPreviewScene->SetEnvironmentVisibility(false, true);

	if (UNiagaraComponent* PreviewComponent = ViewModel->GetPreviewComponent())
	{
		AdvancedPreviewScene->AddComponent(PreviewComponent, PreviewComponent->GetRelativeTransform());
	}

	if (UGaussianSplatComponent* SplatComponent = ViewModel->GetGaussianSplatComponent())
	{
		AdvancedPreviewScene->AddComponent(SplatComponent, SplatComponent->GetRelativeTransform());
	}

	SEditorViewport::Construct(SEditorViewport::FArguments());

	Client->EngineShowFlags.SetGrid(false);
}

SNiagaraGaussianSplatViewport::~SNiagaraGaussianSplatViewport()
{
	if(ViewportClient.IsValid())
	{
		ViewportClient->Viewport = nullptr;
	}
}

void SNiagaraGaussianSplatViewport::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SEditorViewport::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
}

TSharedRef<SEditorViewport> SNiagaraGaussianSplatViewport::GetViewportWidget()
{
	return SharedThis(this);
}

TSharedPtr<FExtender> SNiagaraGaussianSplatViewport::GetExtenders() const
{
	TSharedPtr<FExtender> Result(MakeShareable(new FExtender));
	return Result;
}

void SNiagaraGaussianSplatViewport::OnFloatingButtonClicked()
{
}

TSharedRef<FEditorViewportClient> SNiagaraGaussianSplatViewport::MakeEditorViewportClient()
{
	ViewportClient = MakeShareable( new FNiagaraGaussianSplatViewportClient(*AdvancedPreviewScene.Get(), SharedThis(this)));

	ViewportClient->SetViewLocation(FVector::ZeroVector);
	ViewportClient->SetViewRotation(FRotator::ZeroRotator);
	ViewportClient->SetViewLocationForOrbiting(FVector::ZeroVector);
	ViewportClient->bSetListenerPosition = false;

	ViewportClient->SetRealtime(true);
	ViewportClient->VisibilityDelegate.BindSP(this, &SNiagaraGaussianSplatViewport::IsVisible);
	// Default to orbit camera for parity with the Niagara editor viewport.
	ViewportClient->bUsingOrbitCamera = true;
	
	return ViewportClient.ToSharedRef();
}

TSharedPtr<SWidget> SNiagaraGaussianSplatViewport::BuildViewportToolbar()
{
	// Register the viewport toolbar if another viewport hasn't already (it's shared).
	const FName ViewportToolbarName = "NiagaraGaussianSplatEditor.ViewportToolbar";

	if (!UToolMenus::Get()->IsMenuRegistered(ViewportToolbarName))
	{
		UToolMenu* const ViewportToolbarMenu = UToolMenus::Get()->RegisterMenu(ViewportToolbarName, NAME_None /* parent */, EMultiBoxType::SlimHorizontalToolBar);

		ViewportToolbarMenu->StyleName = "ViewportToolbar";

		// Add the left-aligned part of the viewport toolbar.
		{
			FToolMenuSection& LeftSection = ViewportToolbarMenu->AddSection("Left");
		}

		// Add the right-aligned part of the viewport toolbar.
		{
			FToolMenuSection& RightSection = ViewportToolbarMenu->AddSection("Right");
			RightSection.Alignment = EToolMenuSectionAlign::Last;

			// Add the "Camera" submenu.
			{
				RightSection.AddEntry(UE::UnrealEd::CreateCameraSubmenu(UE::UnrealEd::FViewportCameraMenuOptions().ShowLensControls()));
				const FName SubmenuName = UToolMenus::JoinMenuPaths(ViewportToolbarName, "Camera");
				NiagaraGaussianSplatViewportPrivate::ExtendCameraSubmenu(SubmenuName);
			}

			// Add the "View Modes" sub menu.
			{
	//			// Stay backward-compatible with the old viewport toolbar.
	//			{
	//				const FName ParentSubmenuName = "UnrealEd.ViewportToolbar.View";
	//				// Create our parent menu.
	//				if (!UToolMenus::Get()->IsMenuRegistered(ParentSubmenuName))
	//				{
	//					UToolMenus::Get()->RegisterMenu(ParentSubmenuName);
	//				}

	//				// Register our ToolMenu here first, before we create the submenu, so we can set our parent.
	//				UToolMenus::Get()->RegisterMenu("NiagaraSystemEditor.ViewportToolbar.ViewModes", ParentSubmenuName);
	//			}

				RightSection.AddEntry(UE::UnrealEd::CreateViewModesSubmenu());
			}

	//		RightSection.AddEntry(UE::NiagaraSystemEditor::CreateShowSubmenu());
			RightSection.AddEntry(UE::UnrealEd::CreatePerformanceAndScalabilitySubmenu());

			// Add Preview Scene Submenu
			{
				const FName AssetViewerProfileMenuName = "NiagaraSystemEditor.ViewportToolbar.AssetViewerProfile";
				RightSection.AddEntry(UE::UnrealEd::CreateAssetViewerProfileSubmenu());
				UE::AdvancedPreviewScene::Menus::ExtendAdvancedPreviewSceneSettings(AssetViewerProfileMenuName);
				//UE::NiagaraSystemEditor::ExtendPreviewSceneSettingsSubmenu(AssetViewerProfileMenuName);
				UE::UnrealEd::ExtendPreviewSceneSettingsWithTabEntry(AssetViewerProfileMenuName);
			}
		}
	}

	FToolMenuContext ViewportToolbarContext;
	{
		ViewportToolbarContext.AppendCommandList(AdvancedPreviewScene->GetCommandList());
		ViewportToolbarContext.AppendCommandList(GetCommandList());

		// Add the UnrealEd viewport toolbar context.
		{
			UUnrealEdViewportToolbarContext* const ContextObject = NewObject<UUnrealEdViewportToolbarContext>();
			ContextObject->Viewport = SharedThis(this);
			ContextObject->AssetEditorToolkit = ViewModel->GetEditorToolkit();
			//ContextObject->PreviewSettingsTabId = FNiagaraSystemToolkitModeBase::PreviewSettingsTabId;

			// Hook up our toolbar's filter for supported view modes.
			ContextObject->IsViewModeSupported = UE::UnrealEd::IsViewModeSupportedDelegate::CreateLambda(
				[](EViewModeIndex ViewModeIndex) -> bool
				{
					// This code is taken from SViewportToolBar::IsViewModeSupported
					// SSCSEditorViewportToolBar does not override it, so we just take it as-is
					// TODO: maybe create a private function for it, or move IsViewModeSupported to SEditorViewport

					switch (ViewModeIndex)
					{
					case VMI_PrimitiveDistanceAccuracy:
					case VMI_MaterialTextureScaleAccuracy:
					case VMI_RequiredTextureResolution:
					PRAGMA_DISABLE_DEPRECATION_WARNINGS
					case VMI_Lit_Wireframe:
					PRAGMA_ENABLE_DEPRECATION_WARNINGS
						return false;
					default:
						return true;
					}
				}
			);

			ViewportToolbarContext.AddObject(ContextObject);
		}
	}

	return UToolMenus::Get()->GenerateWidget(ViewportToolbarName, ViewportToolbarContext);
}

EVisibility SNiagaraGaussianSplatViewport::OnGetViewportContentVisibility() const
{
	return SEditorViewport::OnGetViewportContentVisibility();
}

void SNiagaraGaussianSplatViewport::BindCommands()
{
	SEditorViewport::BindCommands();

	const FNiagaraEditorCommands& Commands = FNiagaraEditorCommands::Get();

	CommandList->MapAction(
		Commands.ToggleOrbit,
		FExecuteAction::CreateSP(this, &SNiagaraGaussianSplatViewport::ToggleOrbit),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SNiagaraGaussianSplatViewport::IsToggleOrbitChecked)
	);
}

void SNiagaraGaussianSplatViewport::OnFocusViewportToSelection()
{
	SEditorViewport::OnFocusViewportToSelection();
}

bool SNiagaraGaussianSplatViewport::IsVisible() const
{
	return SEditorViewport::IsVisible();
}

void SNiagaraGaussianSplatViewport::ToggleOrbit()
{
	ViewportClient->ToggleOrbitCamera(!ViewportClient->bUsingOrbitCamera);
}

bool SNiagaraGaussianSplatViewport::IsToggleOrbitChecked() const
{
	return ViewportClient->bUsingOrbitCamera;
}

#undef LOCTEXT_NAMESPACE
