// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionEditorUIModule.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorBuildUtils.h"
#include "Engine/StaticMesh.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "LevelEditor.h"
#include "LevelEditorOutlinerSettings.h"
#include "Interfaces/IPluginManager.h"
#include "MeshPartition.h"
#include "MeshPartitionChannel.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorUIStyle.h"
#include "MeshPartitionModifiersCustomizations.h"
#include "MeshPartitionToggleableConstraintNameCustomization.h"
#include "Modifiers/MeshPartitionTexturePatchModifier.h"
#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h"
#include "Modifiers/MeshPartitionSplineModifier.h"
#include "PropertyEditorModule.h"
#include "ShaderCore.h"
#include "ToolMenus.h"
#include "UI/MeshPartitionSettingsWidget.h"
#include "UnrealEdGlobals.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "UI/MeshPartitionSettingsWidget.h"
#include "MeshPartitionEditorUIStyle.h"
#include "MeshPartitionModifiersCustomizations.h"
#include "PropertyEditorModule.h"
#include "UI/MeshPartitionSettingsWidget.h"
#include "MeshPartitionEditorUIStyle.h"
#include "MeshPartitionModifiersCustomizations.h"
#include "PropertyEditorModule.h"
#include "MeshPartitionModifierActor.h"

#define LOCTEXT_NAMESPACE "FMegaMeshEditorUIModule"

DEFINE_LOG_CATEGORY(LogMegaMeshEditorUI);

namespace UE::MeshPartition
{
void FMegaMeshEditorUIModule::StartupModule()
{
	FMegaMeshEditorUIStyle::Initialize();

	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FMegaMeshEditorUIModule::OnPostEngineInit);

	bHasRegisteredTabSpawners = false;
	RegisterTabSpawners(nullptr);

	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	ScalabilityMenuExtender = MakeShared<FExtender>();

	ScalabilityMenuExtender->AddMenuExtension("PerformanceAndScalability",
							EExtensionHook::After,
							nullptr,
							FMenuExtensionDelegate::CreateRaw(this, &FMegaMeshEditorUIModule::AddScalabilitySubMenu));

	LevelEditorModule.GetMenuExtensibilityManager()->AddExtender(ScalabilityMenuExtender);
}

void FMegaMeshEditorUIModule::ShutdownModule()
{
	if (ScalabilityMenuExtender.IsValid())
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		LevelEditorModule.GetMenuExtensibilityManager()->RemoveExtender(ScalabilityMenuExtender);
	}

	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);

	FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
	if (PropertyEditorModule)
	{
		for (FName ClassName : ClassesToUnregisterOnShutdown)
		{
			PropertyEditorModule->UnregisterCustomClassLayout(ClassName);
		}
		for (FName PropertyName : PropertiesToUnregisterOnShutdown)
		{
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(PropertyName);
		}
	}

	UnregisterTabSpawners();
}

void FMegaMeshEditorUIModule::OnPostEngineInit()
{
	RegisterPropertyEditorCategories();
}

void FMegaMeshEditorUIModule::RegisterPropertyEditorCategories()
{
	static const FName PropertyEditor("PropertyEditor");
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(PropertyEditor);

	PropertyModule.RegisterCustomClassLayout("MeshPartition",
		FOnGetDetailCustomizationInstance::CreateStatic(&FMeshPartitionActorDetails::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(MeshPartition::AMeshPartition::StaticClass()->GetFName());

	PropertyModule.RegisterCustomClassLayout("ProjectMeshLayersModifier",
		FOnGetDetailCustomizationInstance::CreateStatic(&FMegaMeshProjectSculptLayersModifierDetails::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(MeshPartition::UProjectMeshLayersModifier::StaticClass()->GetFName());

	PropertyModule.RegisterCustomClassLayout("TexturePatchModifier", 
		FOnGetDetailCustomizationInstance::CreateStatic(&FMegaMeshTexturePatchDetails::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(MeshPartition::UTexturePatchModifier::StaticClass()->GetFName());

	PropertyModule.RegisterCustomClassLayout("SplineModifier",
		FOnGetDetailCustomizationInstance::CreateStatic(&FSplineSoftObjectPointerDetails::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(MeshPartition::USplineModifier::StaticClass()->GetFName());

	PropertyModule.RegisterCustomPropertyTypeLayout(MeshPartition::FChannelName::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&UE::MeshPartition::FToggleableConstraintNameCustomization::MakeInstance));
	PropertiesToUnregisterOnShutdown.Add(MeshPartition::FChannelName::StaticStruct()->GetFName());

	PropertyModule.RegisterCustomPropertyTypeLayout(MeshPartition::FPriorityLayerName::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&UE::MeshPartition::FToggleableConstraintNameCustomization::MakeInstance));
	PropertiesToUnregisterOnShutdown.Add(MeshPartition::FPriorityLayerName::StaticStruct()->GetFName());

	// ModifierComponent Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("ModifierComponent", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Modifier");
	}
		
	// Boolean Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("BooleanModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("MeshSource");
		Section->AddCategory("Boolean");
		Section->AddCategory("WeightChannels");
	}

	// Instanced Patch Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("InstancedPatchModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
	}

	// Instanced Projection Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("InstancedProjectionModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
	}

	// Lattice Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("LatticeModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("Lattice");
	}

	// Mesh Project Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("MeshProjectModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("MeshSource");
		Section->AddCategory("WeightChannels");
	}

	// Mesh Provider Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("MeshProviderModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
	}

	// Noise Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("NoiseModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("Noise");
		Section->AddCategory("WeightChannels");
	}

	// Patch Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("PatchModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("Patch");
		Section->AddCategory("WeightChannels");

	}

	// Project Sculpt Layers Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("ProjectSculptLayersModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("SculptLayers");
		Section->AddCategory("WeightChannels");
	}

	// Remesh Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("RemeshModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("RemeshOperation");
		Section->AddCategory("Remesh");
		Section->AddCategory("Tessellate");
		Section->AddCategory("DensityWeightChannel");
	}

	// Simple Write Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("SimpleWriteModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
	}

	// Spline Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("SplineModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("Spline");
		Section->AddCategory("EdgeFalloff");
		Section->AddCategory("Interior");
	}

	// Texture Patch Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("TexturePatchModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("Height");
		Section->AddCategory("WeightChannels");
		Section->AddCategory("Tessellation");		
	}

	// Spline Remesh Modifier Sections
	{
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("SplineRemeshModifier", "MeshPartition", LOCTEXT("MeshPartition", "Mesh Partition"));
		Section->AddCategory("Coverage");
		Section->AddCategory("Spline");
		Section->AddCategory("RemeshOperation");
		Section->AddCategory("Remesh");
		Section->AddCategory("Tessellate");
		Section->AddCategory("DensityWeightChannel");
	}

}

void FMegaMeshEditorUIModule::RegisterTabSpawners(const TSharedPtr<FWorkspaceItem>& WorkspaceGroup)
{
	if (bHasRegisteredTabSpawners)
	{
		UnregisterTabSpawners();
	}

	FTabSpawnerEntry& MegaMeshSettingsSpawnerEntry = FGlobalTabmanager::Get()->RegisterNomadTabSpawner("MeshPartitionOutliner",
		FOnSpawnTab::CreateRaw(this, &FMegaMeshEditorUIModule::MakeMegaMeshSettingsTab))
		.SetDisplayName(LOCTEXT("MeshPartitionEditorMeshPartitionOutlinerTitle", "Mesh Partition Outliner"))
		.SetTooltipText(LOCTEXT("MeshPartitionEditorMeshPartitionOutlinerTooltipText", "Open the Mesh Partition Outliner tab, which allows control over Mesh Partition processing layers and modifier visuals."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsMiscCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.LandscapeComponent"));

	if (WorkspaceGroup.IsValid())
	{
		MegaMeshSettingsSpawnerEntry.SetGroup(WorkspaceGroup.ToSharedRef());
	}

	bHasRegisteredTabSpawners = true;
}

void FMegaMeshEditorUIModule::UnregisterTabSpawners()
{
	bHasRegisteredTabSpawners = false;

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner("MeshPartitionOutliner");
}

TSharedRef<SDockTab> FMegaMeshEditorUIModule::MakeMegaMeshSettingsTab(const FSpawnTabArgs&)
{
	TSharedRef<SDockTab> WidgetReflectorTab = SNew(SDockTab)
		.TabRole(NomadTab);
	WidgetReflectorTab->SetContent(GetMegaMeshSettings(WidgetReflectorTab));
	return WidgetReflectorTab;
}

TSharedRef<SWidget> FMegaMeshEditorUIModule::GetMegaMeshSettings(const TSharedRef<SDockTab>& InParentTab)
{
	TSharedPtr<SMegaMeshSettingsWidget> MegaMeshSettings = MegaMeshSettingsPtr.Pin();

	if (!MegaMeshSettings.IsValid())
	{
		MegaMeshSettings = SNew(SMegaMeshSettingsWidget);
		MegaMeshSettingsPtr = MegaMeshSettings;
	}

	return MegaMeshSettings.ToSharedRef();
}

void FMegaMeshEditorUIModule::AddScalabilitySubMenu(FMenuBuilder& InMenuBuilder)
{
	InMenuBuilder.AddSubMenu(LOCTEXT("MegaMeshScalability", "Mesh Partition Scalability"),
							LOCTEXT("MegaMeshScalability_Tooltip", "Mesh Partition Scalability settings"),
							FNewMenuDelegate::CreateRaw(this, &FMegaMeshEditorUIModule::FillScalabilitySubmenu));
}

void FMegaMeshEditorUIModule::FillScalabilitySubmenu(FMenuBuilder& InMenuBuilder)
{
	InMenuBuilder.BeginSection(NAME_None, LOCTEXT("MegaMeshPreviewSectionScalabilitySettings", "Preview Section Simplification"));
	{
		InMenuBuilder.AddWidget(CreateEnablePreviewSectionSimplificationWidget(),
								LOCTEXT("MegaMeshScalabilityEnablePreviewSectionSimplification", "Enable"),
								true,
								true,
								LOCTEXT("MegaMeshScalabilityEnablePreviewSectionSimplification_Tooltip", "Enables PreviewSection Simplification."));

		InMenuBuilder.AddWidget(CreatePreviewSectionSimplificationEdgeLengthWidget(),
								LOCTEXT("MegaMeshScalabilityPreviewSectionSimplificationEdgeLength", "Edge Length"),
								true,
								true,
								LOCTEXT("MegaMeshScalabilityPreviewSectionSimplificationEdgeLength_Tooltip", "Target Edge Length after simplification."));

		InMenuBuilder.AddWidget(CreatePreviewSectionSimplificationMinVertexNumberWidget(),
								LOCTEXT("MegaMeshScalabilityPreviewSectionSimplificationMinVertexNumber", "Min Vertex Number"),
								true,
								true,
								LOCTEXT("MegaMeshScalabilityPreviewSectionSimplificationMinVertexNumber_Tooltip", "Min Vertex Number needed for the simplification to affect preview sections."));
	}
	InMenuBuilder.EndSection();
}

TSharedRef<SWidget> FMegaMeshEditorUIModule::CreateEnablePreviewSectionSimplificationWidget()
{
	return SNew(SBox)
	.HAlign(HAlign_Right)
	[
		SNew(SBox)
		.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
		.WidthOverride(100.0f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([]()
			{
			return CVarMegaMeshEnablePreviewSimplification->GetBool() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([](const ECheckBoxState NewState)
			{
				const bool bEnabled = NewState == ECheckBoxState::Checked;
				CVarMegaMeshEnablePreviewSimplification->Set(bEnabled);
			})
		]
	];
}

TSharedRef<SWidget> FMegaMeshEditorUIModule::CreatePreviewSectionSimplificationEdgeLengthWidget()
{
	return SNew(SBox)
	.HAlign(HAlign_Right)
	[
		SNew(SBox)
		.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
		.WidthOverride(100.0f)
		.IsEnabled_Lambda([]()
		{
			return CVarMegaMeshEnablePreviewSimplification->GetBool();
		})
		[
			SNew(SBorder)
			.Padding(FMargin(1.0f))
			[
				SNew(SSpinBox<float>)
				.Style(&FAppStyle::Get(), "Menu.SpinBox")
				.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
				//todo(luc.eygasier): define these values somewhere, probably project settings.
				.MinSliderValue(0.1)
				.MaxSliderValue(100)
				.Value_Lambda([]()
				{
					return CVarMegaMeshPreviewSimplificationEdgeLength->GetFloat();
				})
				.OnValueChanged_Lambda([](const float NewValue)
				{
					CVarMegaMeshPreviewSimplificationEdgeLength->Set(NewValue);
				})
			]
		]
	];
}

TSharedRef<SWidget> FMegaMeshEditorUIModule::CreatePreviewSectionSimplificationMinVertexNumberWidget()
{
	return SNew(SBox)
	.HAlign(HAlign_Right)
	[
		SNew(SBox)
		.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
		.WidthOverride(100.0f)
		.IsEnabled_Lambda([]()
		{
			return CVarMegaMeshEnablePreviewSimplification->GetBool();
		})
		[
		SNew(SBorder)
		.Padding(FMargin(1.0f))
		[
			SNew(SSpinBox<int32>)
			.Style(&FAppStyle::Get(), "Menu.SpinBox")
			.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
				//todo(luc.eygasier): define these values somewhere, probably project settings.
			.MinSliderValue(1)
			.MaxSliderValue(5000000)
			.Value_Lambda([]()
				{
					return CVarMegaMeshPreviewSimplificationMinVertexNumber->GetInt();
				})
			.OnValueChanged_Lambda([](const int32 NewValue)
				{
					CVarMegaMeshPreviewSimplificationMinVertexNumber->Set(NewValue);
				})
		]
		]
	];
}

IMPLEMENT_MODULE(FMegaMeshEditorUIModule, MeshPartitionEditorUI)
} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
