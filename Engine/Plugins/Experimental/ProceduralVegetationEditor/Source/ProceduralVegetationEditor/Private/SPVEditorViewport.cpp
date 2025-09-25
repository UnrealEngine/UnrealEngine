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
#include "Components/TextRenderComponent.h"

#include "Visualizations/PVScaleVisualizationComponent.h"

#include "Widgets/Input/SNumericEntryBox.h"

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
						const UPVMannequinWidgetContext* Context = Submenu->FindContext<UPVMannequinWidgetContext>();
						
						// Add preference toggles to this section.
						FToolMenuSection& MannequinSection = Submenu->FindOrAddSection(TEXT("PVE_MannequinSettings"),
							LOCTEXT("PVE_MannequinSettingsSectionLabel", "Mannequin Settings"));
						MannequinSection.AddMenuEntry(FPVEditorCommands::Get().ShowMannequin);
						MannequinSection.AddEntry(
							FToolMenuEntry::InitWidget(
								"PVE_MannequinOffset",
								Context->MannequinOffsetWidget.ToSharedRef(),
								LOCTEXT("PVE_MannequinOffsetLabel", "Mannequin Offset"),
								false,
								true,
								false,
								LOCTEXT("PVE_MannequinOffsetTooltip", "Manually Offset the Mannequin")
							)
						);
						FToolMenuSection& ScaleVisSection = Submenu->FindOrAddSection(TEXT("PVE_ScaleVisSettings"),
							LOCTEXT("PVE_ScaleVisSettingsSectionLabel", "Scale Vis. Settings"));
						ScaleVisSection.AddMenuEntry(FPVEditorCommands::Get().ShowScaleVisualization);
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
		Context.AddObject(CreateMannequinWidgetContext(CreateMannequinOffsetWidget()));
	}
	
	return UToolMenus::Get()->GenerateWidget(ToolbarName, Context);
}

void SPVEditorViewport::BindCommands()
{
	SPCGEditorViewport::BindCommands();

	FPVEditorCommands& Commands = FPVEditorCommands::Get();

	CommandList->MapAction(
		Commands.ShowMannequin,
		FExecuteAction::CreateSP(this, &SPVEditorViewport::ToggleShowMannequin),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SPVEditorViewport::IsShowMannequinChecked));

	CommandList->MapAction(
		Commands.ShowScaleVisualization,
		FExecuteAction::CreateSP(this, &SPVEditorViewport::ToggleShowScaleVis),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SPVEditorViewport::IsShowScaleVisChecked));
}

void SPVEditorViewport::InitVisualizationScene()
{
	const FString MannequinPath = TEXT("/ProceduralVegetationEditor/Mannequin/Viewport_Mannequin_T_Pose.Viewport_Mannequin_T_Pose");
	if (UStaticMesh* MannequinMesh = LoadObject<UStaticMesh>(nullptr, MannequinPath))
	{
		MannequinComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		MannequinComponent->SetStaticMesh(MannequinMesh);
		const FBoxSphereBounds MannequinBounds = MannequinComponent->CalcLocalBounds();

		ManagedResources.Add(MannequinComponent);
		AdvancedPreviewScene->AddComponent(MannequinComponent, FTransform::Identity);
		MannequinComponent->SetRelativeLocation(
			FVector((-FocusBounds.BoxExtent.X - MannequinBounds.BoxExtent.X) * 1.5f - GetMannequinOffset(), 0.0, 0.0)
		);
	}

	ScaleVisualizationComponent = NewObject<UPVScaleVisualizationComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	ScaleVisualizationComponent->SetScaleBounds(FocusBounds);

	ManagedResources.Add(ScaleVisualizationComponent);
	AdvancedPreviewScene->AddComponent(ScaleVisualizationComponent, FTransform::Identity);
	for (const TObjectPtr<UTextRenderComponent>& TextRenderComponent : ScaleVisualizationComponent->GetTextRenderComponents())
	{
		ManagedResources.Add(TextRenderComponent);
		AdvancedPreviewScene->AddComponent(TextRenderComponent, FTransform::Identity);
	}
}

void SPVEditorViewport::ResetVisualizationScene()
{
	if (MannequinComponent)
	{
		AdvancedPreviewScene->RemoveComponent(MannequinComponent);
		ManagedResources.Remove(MannequinComponent);
		MannequinComponent->MarkAsGarbage();
		MannequinComponent = nullptr;
	}

	if (ScaleVisualizationComponent)
	{
		for (const TObjectPtr<UTextRenderComponent>& TextRenderComponent : ScaleVisualizationComponent->GetTextRenderComponents())
		{
			if (TextRenderComponent)
			{
				AdvancedPreviewScene->RemoveComponent(TextRenderComponent);
				ManagedResources.Remove(TextRenderComponent);
			}
		}
		AdvancedPreviewScene->RemoveComponent(ScaleVisualizationComponent);
		ManagedResources.Remove(ScaleVisualizationComponent);
		ScaleVisualizationComponent->MarkAsGarbage();
		ScaleVisualizationComponent = nullptr;
	}
}

TSharedRef<SWidget> SPVEditorViewport::CreateMannequinOffsetWidget() const
{
	return SNew(SNumericEntryBox<float>)
		.AllowSpin(true)
		.AllowWheel(true)
		.Delta(5.0f)
		.MinValue(-100.0f)
		.MaxValue(500.0f)
		.MinSliderValue(-100.0f)
		.MaxSliderValue(500.0f)
		.Value_Lambda([this]{ return GetMannequinOffset(); })
		.OnValueChanged_Lambda([this](const float NewValue)
			{
				SetMannequinOffset(NewValue, false);
			})
		.OnValueCommitted_Lambda([this](const float NewValue, ETextCommit::Type)
			{
				SetMannequinOffset(NewValue, true);
			});
}

void SPVEditorViewport::ToggleShowMannequin()
{
	UPVEditorSettings* EditorSettings = GetMutableDefault<UPVEditorSettings>();
	EditorSettings->bShowMannequin = !EditorSettings->bShowMannequin;
	EditorSettings->SaveConfig();

	SetMannequinState(EditorSettings->bShowMannequin);
}

bool SPVEditorViewport::IsShowMannequinChecked() const
{
	return GetDefault<UPVEditorSettings>()->bShowMannequin;
}

void SPVEditorViewport::SetMannequinState(bool InEnable)
{
	if (MannequinComponent)
	{
		MannequinComponent->SetVisibility(InEnable, true);
		Client->Invalidate();
	}
}

void SPVEditorViewport::ToggleShowScaleVis()
{
	UPVEditorSettings* EditorSettings = GetMutableDefault<UPVEditorSettings>();
	EditorSettings->bShowScaleVisualization = !EditorSettings->bShowScaleVisualization;
	EditorSettings->SaveConfig();
	
	SetScaleVisState(EditorSettings->bShowScaleVisualization);
}

bool SPVEditorViewport::IsShowScaleVisChecked() const
{
	return GetMutableDefault<UPVEditorSettings>()->bShowScaleVisualization;
}

void SPVEditorViewport::SetScaleVisState(bool InEnable)
{
	if (ScaleVisualizationComponent)
	{
		ScaleVisualizationComponent->SetVisibility(InEnable, true);
		Client->Invalidate();
	}
}

float SPVEditorViewport::GetMannequinOffset() const
{
	return GetDefault<UPVEditorSettings>()->MannequinOffset;
}

void SPVEditorViewport::SetMannequinOffset(const float NewValue, const bool bSaveConfig) const
{
	UPVEditorSettings* const EditorSettings = GetMutableDefault<UPVEditorSettings>();
	EditorSettings->MannequinOffset = NewValue;
	if (bSaveConfig)
	{
		EditorSettings->SaveConfig();
		return;
	}
	
	if (MannequinComponent)
	{
		const FBoxSphereBounds MannequinBounds = MannequinComponent->CalcLocalBounds();
		MannequinComponent->SetRelativeLocation(
			FVector((-FocusBounds.BoxExtent.X - MannequinBounds.BoxExtent.X) * 1.5f - EditorSettings->MannequinOffset, 0.0, 0.0)
		);
		Client->Invalidate();
	}
}

UPVMannequinWidgetContext* SPVEditorViewport::CreateMannequinWidgetContext(TSharedPtr<SWidget> InOffsetWidget)
{
	UPVMannequinWidgetContext* Context = NewObject<UPVMannequinWidgetContext>();
	Context->MannequinOffsetWidget = InOffsetWidget;
	return Context;
}

void SPVEditorViewport::OnSetupScene()
{
	SPCGEditorViewport::OnSetupScene();

	InitVisualizationScene();
	
	SetMannequinState(IsShowMannequinChecked());
	SetScaleVisState(IsShowScaleVisChecked());
}

void SPVEditorViewport::OnResetScene()
{
	SPCGEditorViewport::OnResetScene();

	ResetVisualizationScene();
}
#undef LOCTEXT_NAMESPACE
