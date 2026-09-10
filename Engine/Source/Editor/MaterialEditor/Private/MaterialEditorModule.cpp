// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEditorModule.h"
#include "MaterialEditorActions.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "IMaterialEditor.h"
#include "MaterialEditor.h"
#include "MaterialEditorUtilities.h"
#include "MaterialInstanceEditor.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionConvert.h"
#include "Materials/MaterialExpressionEvaluate.h"
#include "Materials/MaterialEditorBridge.h"
#include "MaterialGraph/MaterialGraphNode.h"
#include "MaterialEditor/MaterialNodes/SGraphNodeMaterialConvert.h"
#include "MaterialEditor/MaterialNodes/SGraphNodeMaterialEvaluate.h"
#include "Settings/EditorExperimentalSettings.h"
#include "ContentBrowserModule.h"
#include "Styling/AppStyle.h"
#include "ContentBrowserDelegates.h"
#include "Interfaces/IPluginManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Images/SImage.h"
#include "Misc/EngineBuildSettings.h"
#include "MaterialEditorSettings.h"
#include "EdGraphUtilities.h"
#include "ISettingsModule.h"
#include "MaterialEditorGraphPanelPinFactory.h"
#include "SubstrateMaterialEditorStyle.h"
#include "MaterialEditorDetailCustomization.h"
#include "MaterialEditorHelpers.h"
#include "MaterialExpressionClasses.h"
#include "MaterialGraphConnectionDrawingPolicy.h"
#include "MaterialEditingLibrary.h"
#include "MaterialPropertyHelpers.h"
#include "FindInMaterial.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

const FName MaterialEditorAppIdentifier = FName(TEXT("MaterialEditorApp"));
const FName MaterialInstanceEditorAppIdentifier = FName(TEXT("MaterialInstanceEditorApp"));

namespace MaterialEditorModuleConstants
{
	const static FName SettingsContainerName("Editor");
	const static FName SettingsCategoryName("ContentEditors");
	const static FName SettingsSectionName("Material Editor");
}

/**
 * Material editor module
 */
class FMaterialEditorModule : public IMaterialEditorModule
{
public:
	/** Constructor, set up console commands and variables **/
	FMaterialEditorModule()
	{
		// Trigger a redraw of post process preview materials when this debug setting changes
		IConsoleVariable* CVarPostProcessUserSceneTextureDebug = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PostProcessing.UserSceneTextureDebug"));
		if (CVarPostProcessUserSceneTextureDebug)
		{
			CVarPostProcessUserSceneTextureDebug->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([this](IConsoleVariable* Variable)
			{
				FMaterialEditorUtilities::RefreshPostProcessPreviewMaterials(nullptr, /* bRedrawOnly= */ true);
			}));
		}
	}

	/**
	 * Called right after the module DLL has been loaded and the module object has been created
	 */
	virtual void StartupModule() override
	{
		// Editor init paths (e.g. FMaterialStats::Initialize) use these commands before the per-editor Register calls run
		FMaterialEditorCommands::Register();

		bNewTranslatorUIEnabled = FMaterialEditorHelpers::IsNewMaterialTranslatorUIEnabled();
		NewTranslatorUISinkHandle = IConsoleManager::Get().RegisterConsoleVariableSink_Handle(
			FConsoleCommandDelegate::CreateRaw(this, &FMaterialEditorModule::OnNewMaterialTranslatorUICVarChanged));

		MenuExtensibilityManager = MakeShareable(new FExtensibilityManager);
		ToolBarExtensibilityManager = MakeShareable(new FExtensibilityManager);

		ISettingsModule* SettingsModule = FModuleManager::LoadModulePtr<ISettingsModule>("Settings");
		if (SettingsModule)
		{
			SettingsModule->RegisterSettings(
				MaterialEditorModuleConstants::SettingsContainerName,
				MaterialEditorModuleConstants::SettingsCategoryName,
				MaterialEditorModuleConstants::SettingsSectionName,
				NSLOCTEXT("MaterialEditorModule", "SettingsName", "Material Editor"),
				NSLOCTEXT("MaterialEditorModule", "SettingsDesc", "Settings related to the material editor."),
				GetMutableDefault<UMaterialEditorSettings>());
		}

		// Register customizaed detail panel layouts
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(
			"MaterialExpressionColorRamp",
			FOnGetDetailCustomizationInstance::CreateStatic(&FMaterialExpressionColorRampCustomization::MakeInstance)
		);
		PropertyModule.RegisterCustomClassLayout(
			"MaterialExpressionOperator",
			FOnGetDetailCustomizationInstance::CreateStatic(&FMaterialExpressionOperatorCustomization::MakeInstance)
		);

		// Register a callback to bulk update materials when many materials are edited and saved via the property matrix.
		OnPropertyMatrixAssetsSavedDelegateHandle = PropertyModule.OnPropertyMatrixAssetsSaved().AddLambda([](const TArray<UObject*>& SavedObjects)
		{
			TArray<UMaterial*> Materials;
			Materials.Reserve(SavedObjects.Num());
			for (UObject* Object : SavedObjects)
			{
				if (UMaterial* Material = Cast<UMaterial>(Object))
				{
					Materials.Add(Material);
				}
			}
			UMaterialEditingLibrary::RecompileMaterials(Materials, UMaterialEditingLibrary::FOnItemComplete::CreateLambda([]() {}));
		});

		GraphPanelPinFactory = MakeShared<FMaterialEditorGraphPanelPinFactory>();
		FEdGraphUtilities::RegisterVisualPinFactory(GraphPanelPinFactory);

		GraphConnectionFactory = MakeShared<FMaterialEditorGraphPinConnectionFactory>();
		FEdGraphUtilities::RegisterVisualPinConnectionFactory(GraphConnectionFactory);

		FSubstrateMaterialEditorStyle::Initialize();

		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			FindInAllMaterialsTabId,
			FOnSpawnTab::CreateLambda(
				[](const FSpawnTabArgs&) -> TSharedRef<SDockTab>
				{
					TSharedRef<SDockTab> NewTab = SNew(SDockTab)
						.TabRole(ETabRole::NomadTab)
						.Label(NSLOCTEXT("MaterialEditorModule", "FindInAllMaterialsTab", "Find in Materials"));
					NewTab->SetContent(SNew(SFindInAllMaterials));
					return NewTab;
				}
			)
		)
		.SetDisplayName(NSLOCTEXT("MaterialEditorModule", "FindInAllMaterials", "Find in Materials"))
		.SetTooltipText(NSLOCTEXT("MaterialEditorModule", "FindInAllMaterialsTooltip", "Search for nodes across all Materials and Material Functions in the project"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Tabs.FindResults"));

		UMaterialExpression::RegisterCustomGraphNodeWidgetFactory(UMaterialExpressionConvert::StaticClass(),
			[](UMaterialExpression* Expression) -> TSharedPtr<SGraphNodeMaterialBase>
			{
				if (UMaterialGraphNode* MaterialGraphNode = Cast<UMaterialGraphNode>(Expression->GraphNode))
				{
					return SNew(SGraphNodeMaterialConvert, MaterialGraphNode);
				}
				return nullptr;
			});
		UMaterialExpression::RegisterCustomGraphNodeWidgetFactory(UMaterialExpressionEvaluate::StaticClass(),
			[](UMaterialExpression* Expression) -> TSharedPtr<SGraphNodeMaterialBase>
			{
				if (UMaterialGraphNode* MaterialGraphNode = Cast<UMaterialGraphNode>(Expression->GraphNode))
				{
					return SNew(SGraphNodeMaterialEvaluate, MaterialGraphNode);
				}
				return nullptr;
			});
		FMaterialEditorBridge::RebuildMaterialInstanceEditors = [](UMaterial* BaseMaterial)
			{
				UMaterialEditingLibrary::RebuildMaterialInstanceEditors(BaseMaterial);
			};
		FMaterialEditorBridge::InitExpressions = [](UMaterial* Material)
			{
				FMaterialEditorUtilities::InitExpressions(Material);
			};

		FMaterialEditorBridge::GetReachableMaterialParameters = &FMaterialEditorUtilities::GetVisibleMaterialParameters;
	}

	/**
	 * Called before the module is unloaded, right before the module object is destroyed.
	 */
	virtual void ShutdownModule() override
	{
		IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(NewTranslatorUISinkHandle);

		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(FindInAllMaterialsTabId);

		FEdGraphUtilities::UnregisterVisualPinFactory(GraphPanelPinFactory);

		MenuExtensibilityManager.Reset();
		ToolBarExtensibilityManager.Reset();

		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomClassLayout("MaterialExpressionColorRamp");
			PropertyModule.UnregisterCustomClassLayout("MaterialExpressionOperator");
			PropertyModule.OnPropertyMatrixAssetsSaved().Remove(OnPropertyMatrixAssetsSavedDelegateHandle);
		}
		
		FSubstrateMaterialEditorStyle::Shutdown();

		// Clear the Engine-side hooks/factories that point into this module so they don't dangle if MaterialEditor
		// is unloaded (hot reload / live coding) while Engine stays loaded.
		// StaticClass() dereferences a UObject; at shutdown this module can unload after the object system is torn down.
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			UMaterialExpression::UnregisterCustomGraphNodeWidgetFactory(UMaterialExpressionConvert::StaticClass());
			UMaterialExpression::UnregisterCustomGraphNodeWidgetFactory(UMaterialExpressionEvaluate::StaticClass());
		}
		FMaterialEditorBridge::InitExpressions = nullptr;
		FMaterialEditorBridge::RebuildMaterialInstanceEditors = nullptr;
		FMaterialEditorBridge::GetReachableMaterialParameters = nullptr;
	}

	/**
	 * Creates a new material editor, either for a material or a material function
	 */
	virtual TSharedRef<IMaterialEditor> CreateMaterialEditor(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UMaterial* Material) override
	{
		TSharedRef<FMaterialEditor> NewMaterialEditor(new FMaterialEditor());
		Material->SetMarkTextureAsEditorStreamingPool(true);
		NewMaterialEditor->InitEditorForMaterial(Material);
		OnMaterialEditorOpened().Broadcast(NewMaterialEditor);
		NewMaterialEditor->InitMaterialEditor(Mode, InitToolkitHost, Material);
		return NewMaterialEditor;
	}

	virtual TSharedRef<IMaterialEditor> CreateMaterialEditor(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UMaterialFunction* MaterialFunction) override
	{
		TSharedRef<FMaterialEditor> NewMaterialEditor(new FMaterialEditor());
		NewMaterialEditor->InitEditorForMaterialFunction(MaterialFunction);
		OnMaterialFunctionEditorOpened().Broadcast(NewMaterialEditor);
		NewMaterialEditor->InitMaterialEditor(Mode, InitToolkitHost, MaterialFunction);
		return NewMaterialEditor;
	}

	virtual TSharedRef<IMaterialEditor> CreateMaterialInstanceEditor(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UMaterialInstance* MaterialInstance) override
	{
		TSharedRef<FMaterialInstanceEditor> NewMaterialInstanceEditor(new FMaterialInstanceEditor());
		MaterialInstance->SetMarkTextureAsEditorStreamingPool(true);
		NewMaterialInstanceEditor->InitEditorForMaterial(MaterialInstance);
		OnMaterialInstanceEditorOpened().Broadcast(NewMaterialInstanceEditor);
		NewMaterialInstanceEditor->InitMaterialInstanceEditor(Mode, InitToolkitHost, MaterialInstance);
		return NewMaterialInstanceEditor;
	}

	virtual TSharedRef<IMaterialEditor> CreateMaterialInstanceEditor(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UMaterialFunctionInstance* MaterialFunction) override
	{
		TSharedRef<FMaterialInstanceEditor> NewMaterialInstanceEditor(new FMaterialInstanceEditor());
		NewMaterialInstanceEditor->InitEditorForMaterialFunction(MaterialFunction);
		OnMaterialInstanceEditorOpened().Broadcast(NewMaterialInstanceEditor);
		NewMaterialInstanceEditor->InitMaterialInstanceEditor(Mode, InitToolkitHost, MaterialFunction);
		return NewMaterialInstanceEditor;
	}
	
	virtual void GetVisibleMaterialParameters(const class UMaterial* Material, class UMaterialInstance* MaterialInstance, TArray<FMaterialParameterInfo>& VisibleExpressions) override
	{
		FMaterialEditorUtilities::GetVisibleMaterialParameters(Material, MaterialInstance, VisibleExpressions);
	}

	virtual void LayoutMaterialExpressions(UMaterial* Material) override
	{
		UMaterialEditingLibrary::LayoutMaterialExpressions(Material);
	}

	virtual void UpdateMaterialFunction(UMaterialFunctionInterface* MaterialFunction, UMaterial* PreviewMaterial) override
	{
		UMaterialEditingLibrary::UpdateMaterialFunction(MaterialFunction, PreviewMaterial);
	}

	virtual void GetRepresentativeShaderTypesAndDescriptions(TMap<FName, TArray<FMaterialStatsUtils::FRepresentativeShaderInfo>>& OutShaderTypeNameAndDescriptions, const FMaterial* TargetMaterial) override
	{
		FMaterialStatsUtils::GetRepresentativeShaderTypesAndDescriptions(OutShaderTypeNameAndDescriptions, TargetMaterial);
	}

	virtual FEditorParameterGroup& GetParameterGroup(UMaterial* InMaterial, FName& ParameterGroup, TArray<FEditorParameterGroup>& ParameterGroups) override
	{
		return FMaterialPropertyHelpers::GetParameterGroup(InMaterial, ParameterGroup, ParameterGroups);
	}

	virtual bool HasMaterialWizardConfiguration() const override
	{
		return GetDefault<UMaterialEditorSettings>()->MaterialWizardConfiguration != nullptr;
	}

	virtual bool HasMaterialInstanceWizardConfiguration() const override
	{
		return GetDefault<UMaterialEditorSettings>()->MaterialInstanceWizardConfiguration != nullptr;
	}

	/** Gets the extensibility managers for outside entities to extend material editor's menus and toolbars */
	virtual TSharedPtr<FExtensibilityManager> GetMenuExtensibilityManager() override { return MenuExtensibilityManager; }
	virtual TSharedPtr<FExtensibilityManager> GetToolBarExtensibilityManager() override { return ToolBarExtensibilityManager; }

private:
	/** Handle live update of r.Material.Translator.EnableNew/EnableNewUI. */
	void OnNewMaterialTranslatorUICVarChanged()
	{
		const bool bEnabled = FMaterialEditorHelpers::IsNewMaterialTranslatorUIEnabled();
		if (bEnabled != bNewTranslatorUIEnabled)
		{
			bNewTranslatorUIEnabled = bEnabled;
			MaterialExpressionClasses::Get()->Invalidate();
			FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).RequestRefreshOfAllDetailsPanels();
		}
	}

	TSharedPtr<FExtensibilityManager> MenuExtensibilityManager;
	TSharedPtr<FExtensibilityManager> ToolBarExtensibilityManager;
	TSharedPtr<FMaterialEditorGraphPanelPinFactory> GraphPanelPinFactory;
	TSharedPtr<FGraphPanelPinConnectionFactory> GraphConnectionFactory;
	FDelegateHandle OnPropertyMatrixAssetsSavedDelegateHandle;

	bool bNewTranslatorUIEnabled = false;
	FConsoleVariableSinkHandle NewTranslatorUISinkHandle;
};

IMPLEMENT_MODULE( FMaterialEditorModule, MaterialEditor );
