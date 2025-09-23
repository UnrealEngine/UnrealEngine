// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPVEditorViewport.h"
#include "AdvancedPreviewScene.h"
#include "AdvancedPreviewSceneMenus.h"
#include "PVEditorCommands.h"
#include "PVEditorSettings.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"

#define LOCTEXT_NAMESPACE "PVEditorViewportToolbarSections"

FToolMenuEntry SPVEditorViewport::CreateSettingsToolbarMenu()
{
	return FToolMenuEntry::InitDynamicEntry(TEXT("PVE Settings"), FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
		{
			FToolMenuEntry& Entry = Section.AddSubMenu(
				/*Name=*/TEXT("PVESettingsSubmenu"),
				FText::GetEmpty(),
				FText::GetEmpty(),
				FNewToolMenuDelegate::CreateLambda([](UToolMenu* Submenu)
				{
					// Add preference toggles to this section.
					FToolMenuSection& PreferencesSection = Submenu->FindOrAddSection(TEXT("PVEMannequinSettings"), LOCTEXT("PVEMannequinSettingsSectionLabel", "Mannequin Settings"));
					PreferencesSection.AddMenuEntry(FPVEditorCommands::Get().ShowMannequin);
				}),
				/*bInOpenSubMenuOnClick=*/false,
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.GameSettings"));
		}));
}

TSharedPtr<SWidget> SPVEditorViewport::BuildViewportToolbar()
{
	check(AdvancedPreviewScene.IsValid());

	const FName ToolbarName = "PVE.ViewportToolbar";
	
	if (!UToolMenus::Get()->IsMenuRegistered(ToolbarName))
	{
		UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(ToolbarName, /*Parent=*/NAME_None, EMultiBoxType::SlimHorizontalToolBar);
		Menu->StyleName = "ViewportToolbar";
		Menu->AddSection("Left");
		
		FToolMenuSection& RightSection = Menu->AddSection("Right");
		RightSection.Alignment = EToolMenuSectionAlign::Last;
		RightSection.AddEntry(UE::UnrealEd::CreateCameraSubmenu(UE::UnrealEd::FViewportCameraMenuOptions().ShowAll()));
		RightSection.AddEntry(UE::UnrealEd::CreateViewModesSubmenu());
		RightSection.AddEntry(UE::UnrealEd::CreateDefaultShowSubmenu());
		RightSection.AddEntry(UE::UnrealEd::CreateAssetViewerProfileSubmenu());
		UE::AdvancedPreviewScene::Menus::ExtendAdvancedPreviewSceneSettings(
			"PVE.ViewportToolbar.AssetViewerProfile",
			UE::AdvancedPreviewScene::Menus::FSettingsOptions().ShowToggleGrid(false)
		);

		RightSection.AddEntry(CreateSettingsToolbarMenu());
	}

	FToolMenuContext Context;
	{
		Context.AppendCommandList(AdvancedPreviewScene->GetCommandList());
		Context.AppendCommandList(GetCommandList());
		Context.AddExtender(GetExtenders());
		Context.AddObject(UE::UnrealEd::CreateViewportToolbarDefaultContext(GetViewportWidget()));
	}
	
	return UToolMenus::Get()->GenerateWidget(ToolbarName, Context);
}

void SPVEditorViewport::BindCommands()
{
	SPCGEditorViewport::BindCommands();

	const FPVEditorCommands& Commands = FPVEditorCommands::Get();

	CommandList->MapAction(
		Commands.ShowMannequin,
		FExecuteAction::CreateSP(this, &SPVEditorViewport::ToggleShowManniquen),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SPVEditorViewport::IsShowManniquenChecked));
}

void SPVEditorViewport::SetMannequinState(bool InEnable)
{
	UStaticMesh* MannequinMesh = LoadObject<UStaticMesh>(
		nullptr,
		TEXT("/ProceduralVegetationEditor/Mannequin/Viewport_Mannequin_T_Pose.Viewport_Mannequin_T_Pose")
	);

	if (!MannequinMesh)
	{
		return;
	}
	
	if (InEnable)
	{
		UStaticMeshComponent* MannequinComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		MannequinComponent->SetStaticMesh(MannequinMesh);
		FBoxSphereBounds MannequinBounds = MannequinComponent->CalcLocalBounds();

		ManagedResources.Add(MannequinComponent);
		AdvancedPreviewScene->AddComponent(
			MannequinComponent,
			FTransform(FVector((-MannequinBounds.BoxExtent.X - MannequinBounds.BoxExtent.X) * 1.5f, 0, 0))
		);
	}
	else
	{
		for (TObjectPtr<UObject> ManagedResource : ManagedResources)
		{
			if (UStaticMeshComponent* ActorComponent = Cast<UStaticMeshComponent>(ManagedResource))
			{
				if (ActorComponent->GetStaticMesh()->GetFName() == MannequinMesh->GetFName())
				{
					AdvancedPreviewScene->RemoveComponent(ActorComponent);
				}
			}
		}
	}

	Client->Invalidate();
}

void SPVEditorViewport::ToggleShowManniquen()
{
	UPVEditorSettings* EditorSettings = GetMutableDefault<UPVEditorSettings>();
	EditorSettings->bShowMannequin = !EditorSettings->bShowMannequin;

	SetMannequinState(EditorSettings->bShowMannequin);
}

bool SPVEditorViewport::IsShowManniquenChecked() const
{
	return GetDefault<UPVEditorSettings>()->bShowMannequin;
}

void SPVEditorViewport::OnSetupScene()
{
	SPCGEditorViewport::OnSetupScene();

	SetMannequinState(IsShowManniquenChecked());
}

void SPVEditorViewport::OnResetScene()
{
	SPCGEditorViewport::OnResetScene();

	SetMannequinState(IsShowManniquenChecked());
}
#undef LOCTEXT_NAMESPACE
