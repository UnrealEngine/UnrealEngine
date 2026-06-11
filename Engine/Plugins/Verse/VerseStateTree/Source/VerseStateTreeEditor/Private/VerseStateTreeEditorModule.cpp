// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorModeManager.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "Toolkits/AssetEditorModeUILayer.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "ToolMenus.h"

#include "StateTreeEditorMode.h"
#include "StateTreeEditorModeToolkit.h"
#include "StateTreeEditorModule.h"
#include "VerseStateTreeCodeGenerator.h"
#include "VerseStateTreeEditorSchema.h"
#include "VerseStateTreeSchema.h"
#include "VerseStateTreeTaskFunction.h"
#include "VerseStateTreeTaskFunctionDetail.h"

#define LOCTEXT_NAMESPACE "VerseStateTreeEditorModule"

namespace UE::VerseStateTree
{

class FEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FStateTreeEditorModule& StateTreeEditorModule = FStateTreeEditorModule::GetModule();
		StateTreeEditorModule.RegisterEditorSchemaClass(USchema::StaticClass(), UEditorSchema::StaticClass());

		// Register the details customizer
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(FTaskFunction::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FTaskFunctionTypeCustomization::MakeInstance));

		//Workspace::IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::Get().LoadModuleChecked<Workspace::IWorkspaceEditorModule>("WorkspaceEditor");
		//ExtendToolMenuContext = WorkspaceEditorModule.OnExtendToolMenuContext().AddLambda([](const TWeakPtr<Workspace::IWorkspaceEditor>& InWorkspaceEditor, FToolMenuContext& InContext)
		//	{
		//		if (UAssetEditorToolkitMenuContext* ToolkitContextObject = InContext.FindContext<UAssetEditorToolkitMenuContext>())
		//		{
		//			if (GetVerseSchema(GetStateTree(ToolkitContextObject)) != nullptr)
		//			{
		//				UToolMenuProfileContext* ProfileContext = NewObject<UToolMenuProfileContext>();
		//				ProfileContext->ActiveProfiles.Add("StateTreeEditModeDisabledProfile");
		//				InContext.AddObject(ProfileContext);
		//			}
		//		}
		//	});

		UToolMenu* ToolBar = UToolMenus::Get()->ExtendMenu("AssetEditor.StateTreeEditor.ToolBar");
		check(ToolBar);
		FCustomizedToolMenu* MenuCustomization = ToolBar->AddMenuCustomization();
		MenuCustomization->AddEntry(TEXT("CompileCommands"))->Visibility = ECustomizedToolMenuVisibility::Hidden;

		static const FToolMenuInsert InsertLast(NAME_None, EToolMenuInsertType::Last);
		FToolMenuSection& CompileSection = ToolBar->AddSection("Compile", FText(), InsertLast);
		CompileSection.AddDynamicEntry("GenerateVerseCommands", FNewToolMenuSectionDelegate::CreateStatic(&FEditorModule::GenerateVerseCommand));
	}
	
	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			if (FStateTreeEditorModule* StateTreeEditorModule = FStateTreeEditorModule::GetModulePtr())
			{
				StateTreeEditorModule->UnregisterEditorSchemaClass(USchema::StaticClass());
			}

			if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
			{
				PropertyModule->UnregisterCustomPropertyTypeLayout(FTaskFunction::StaticStruct()->GetFName());
			}
		}
	}

	static UStateTree* GetStateTree(UAssetEditorToolkitMenuContext* ToolkitContextObject)
	{
		if (ToolkitContextObject == nullptr)
		{
			return nullptr;
		}
		TSharedPtr<FAssetEditorToolkit> SharedToolkit = ToolkitContextObject->Toolkit.Pin();
		if (!SharedToolkit.IsValid())
		{
			return nullptr;
		}
		UStateTreeEditorMode* Mode = Cast<UStateTreeEditorMode>(SharedToolkit->GetEditorModeManager().GetActiveScriptableMode(UStateTreeEditorMode::EM_StateTree));
		if (Mode == nullptr)
		{
			return nullptr;
		}
		TSharedPtr<FModeToolkit> Toolkit = Mode->GetToolkit().Pin();
		if (!Toolkit.IsValid())
		{
			return nullptr;
		}
		TSharedPtr<FStateTreeEditorModeToolkit> StateTreeEditorModeToolkit = StaticCastSharedPtr<FStateTreeEditorModeToolkit>(Toolkit);
		if (!StateTreeEditorModeToolkit.IsValid())
		{
			return nullptr;
		}

		return StateTreeEditorModeToolkit->GetStateTree();
	}

	static USchema* GetVerseSchema(UStateTree* StateTree)
	{
		if (StateTree == nullptr)
		{
			return nullptr;
		}
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree->EditorData);
		if (EditorData == nullptr)
		{
			return nullptr;
		}
		UStateTreeSchema* Schema = EditorData->Schema.Get();
		return Cast<USchema>(Schema);
	}

	static void GenerateVerse(TNotNull<const UStateTree*> StateTree)
	{
		UE_LOGF(LogTemp, Warning, "%ls", *FCodeGenerator::Generate(StateTree));
	}

	static void GenerateVerseCommand(FToolMenuSection& InSection)
	{
		UToolMenuProfileContext* ProfileContext = NewObject<UToolMenuProfileContext>();
		ProfileContext->ActiveProfiles.Add("StateTreeEditModeDisabledProfile");
		InSection.Context.AddObject(ProfileContext);

		if (UAssetEditorToolkitMenuContext* ToolkitContextObject = InSection.FindContext<UAssetEditorToolkitMenuContext>())
		{
			static const FName CompileStatusBackground("Blueprint.CompileStatus.Background");
			static const FName CompileStatusGood("Blueprint.CompileStatus.Overlay.Good");

			FToolMenuEntry& GenerateVerseButton = InSection.AddEntry(
				FToolMenuEntry::InitToolBarButton(
					"GenerateVerse",
					FUIAction(
						FExecuteAction::CreateLambda(
							[WeakObject = TWeakObjectPtr<UAssetEditorToolkitMenuContext>(ToolkitContextObject)]()
							{
								if (UAssetEditorToolkitMenuContext* ToolkitContextObject = WeakObject.Get())
								{
									const UStateTree* StateTree = GetStateTree(ToolkitContextObject);
									if (StateTree)
									{
										GenerateVerse(StateTree);
									}
								}
							}),
						FCanExecuteAction(),
						FIsActionChecked(),
						FIsActionButtonVisible::CreateLambda(
							[WeakObject = TWeakObjectPtr<UAssetEditorToolkitMenuContext>(ToolkitContextObject)]() -> bool
							{
								if (UAssetEditorToolkitMenuContext* ToolkitContextObject = WeakObject.Get())
								{
									return GetVerseSchema(GetStateTree(ToolkitContextObject)) != nullptr;
								}
								return false;
							})
						),
					LOCTEXT("GenerateVerse", "Generate Verse"),
					LOCTEXT("GenerateVerseTooltip", "Generate Verse."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), CompileStatusBackground, NAME_None, CompileStatusGood)
				));
			GenerateVerseButton.Name = "StateTree";
			GenerateVerseButton.StyleNameOverride = "CalloutToolbar";

			//FToolMenuEntry& GenerateVerseOptions = InSection.AddEntry(FToolMenuEntry::InitComboButton(
			//	"GenerateVerseOptionsComboButton",
			//	FUIAction(),
			//	FNewToolMenuDelegate::CreateStatic(&UE::StateTree::Editor::Internal::GenerateCompileOptionsMenu),
			//	LOCTEXT("GenerateVerseOptionsOptions_ToolbarTooltip", "Options to customize how State Trees compile")
			//));
			//GenerateVerseOptions.StyleNameOverride = "CalloutToolbar";
			//GenerateVerseOptions.ToolBarData.bSimpleComboBox = true;
		}
	}

};

} //namespace UE::VerseStateTree

IMPLEMENT_MODULE(UE::VerseStateTree::FEditorModule, VerseStateTreeEditor);

#undef LOCTEXT_NAMESPACE
