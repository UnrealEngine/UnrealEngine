// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFChooserEditorModule.h"

#include <IChooserTableView.h>

#include "Modules/ModuleManager.h"
#include "IAnimNextEditorModule.h"
#include "IWorkspaceEditorModule.h"
#include "IWorkspaceEditor.h"
#include "UAFGraphChooserWidget.h"
#include "UAFVariableMenus.h"
#include "UAFAnimChooser.h"
#include "Toolkits/AssetEditorModeUILayer.h"
#include "ChooserEditorStyle.h"
#include "ChooserPropertyAccess.h"
#include "ContextObjectStore.h"
#include "EditorModeManager.h"
#include "IChooserEditorModule.h"
#include "UAFChooserEditorMode.h"
#include "WorkspaceItemMenuContext.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "Styling/StyleColors.h"
#include "UAFAnimChooserOutlinerData.h"

#define LOCTEXT_NAMESPACE "UAFChooserEditorModule"

namespace UE::UAF::ChooserEditor
{
	
void MakeParentExport(UObject* Object, FWorkspaceOutlinerItemExport& RootExport, FWorkspaceOutlinerItemExport& Export)
{
	if (RootExport.GetTopLevelAssetPath() == Object)
	{
		Export = RootExport;
	}
	else
	{
		FWorkspaceOutlinerItemExport ParentExport;
		MakeParentExport(Object->GetOuter(), RootExport, ParentExport);
		
		Export = FWorkspaceOutlinerItemExport(FName(Object->GetPathName()), ParentExport);
	}
}

// create a WorkspaceOutlinerItemExport for a chooser or nested chooser for use with FWorkspaceEditor::OpenExports
void MakeChooserExport(UChooserTable* Chooser, FWorkspaceOutlinerItemExport &OutExport)
{
	FWorkspaceOutlinerItemExport RootChooserAssetExport(FWorkspaceOutlinerItemExport(Chooser->GetRootChooser()->GetFName(), Chooser->GetRootChooser()));

	if (Chooser == Chooser->GetRootChooser())
	{
		OutExport = RootChooserAssetExport;
	}
	else
	{
		FWorkspaceOutlinerItemExport ParentExport;
		MakeParentExport(Chooser->GetOuter(), RootChooserAssetExport, ParentExport);

		OutExport = FWorkspaceOutlinerItemExport(FName(Chooser->GetPathName()), ParentExport);
	}
}

void FModule::StartupModule()
{
	RegisterChooserWidgets();
	RegisterVariableMenus();
	

	Editor::IAnimNextEditorModule& AnimNextEditorModule = FModuleManager::Get().LoadModuleChecked<Editor::IAnimNextEditorModule>("UAFEditor");	
	AnimNextEditorModule.AddWorkspaceSupportedAssetClass(UUAFAnimChooserTable::StaticClass()->GetClassPathName());
	
	Workspace::IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::Get().LoadModuleChecked<Workspace::IWorkspaceEditorModule>("WorkspaceEditor");
	
	Workspace::FObjectDocumentArgs ChooserDocumentArgs(
    		Workspace::FOnMakeDocumentWidget::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext)-> TSharedRef<SWidget>
    		{
    			UObject* Object = InContext.Document.Object;
    			if(const FUAFChooserOutlinerItemData* ItemData = InContext.Document.Export.GetData().GetPtr<FUAFChooserOutlinerItemData>())
    			{
					if(UObject* LoadedObject = ItemData->ChooserPath.TryLoad())
					{
						Object = LoadedObject;
					}
    				
    			}
    				
    			if (UChooserTable* Chooser = Cast<UChooserTable>(Object))
    			{
					TWeakPtr<Workspace::IWorkspaceEditor> WeakWorkspaceEditor = InContext.WorkspaceEditor;
					UE::ChooserEditor::IChooserEditorModule& ChooserEditorModule = FModuleManager::Get().LoadModuleChecked<UE::ChooserEditor::IChooserEditorModule>("ChooserEditor");
					TSharedPtr<UE::ChooserEditor::IChooserTableViewModel> Model = ChooserEditorModule.CreateChooserTableViewModel(Chooser);
    				Model->SetOpenObjectDelegate(UE::ChooserEditor::FOpenObject::CreateLambda([WeakWorkspaceEditor](UObject* Object)
    					{
							if (const TSharedPtr<Workspace::IWorkspaceEditor> SharedWorkspaceEditor = WeakWorkspaceEditor.Pin())
							{
								if (UChooserTable* Chooser = Cast<UChooserTable>(Object))
								{
									FWorkspaceOutlinerItemExport ChooserAssetExport;
									MakeChooserExport(Chooser, ChooserAssetExport);
									SharedWorkspaceEditor->OpenExports({ChooserAssetExport});
								}
							}
    					}
    					));

					TSharedPtr<SWidget> ChooserTableView = ChooserEditorModule.CreateChooserTableView(Model, InContext.WorkspaceEditor->GetToolkitCommands());

    				Model->RegisterMenus(InContext.WorkspaceEditor->GetToolkitCommands());
    				
    				TSharedPtr<IDetailsView> DetailsView = InContext.WorkspaceEditor->GetDetailsView();
    				
					Model->SetShowDetailsDelegate(UE::ChooserEditor::FShowDetails::CreateLambda([DetailsViewWeakPtr = DetailsView.ToWeakPtr()](const TArray<UObject*>& Objects)
					{
						if (TSharedPtr<IDetailsView> Details = DetailsViewWeakPtr.Pin())
						{
							Details->SetObjects(Objects, true);
						}
					}));
    				
    				Model->RefreshAll();
    				
    				return ChooserTableView.ToSharedRef();
    			}	
    				
    			return SNullWidget::NullWidget;
    		}
    	), Workspace::WorkspaceTabs::TopMiddleDocumentArea );
    	
    	ChooserDocumentArgs.OnGetTabName = Workspace::FOnGetTabName::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext)
    	{
			if (UChooserTable* Chooser = InContext.Document.GetTypedObject<UChooserTable>())
			{
				return FText::FromName(Chooser->GetFName());
			}
			else
			{
				return LOCTEXT("ChooserTable", "ChooserTable");
			}
    	});
    
    	ChooserDocumentArgs.DocumentEditorMode = UUAFChooserEditorMode::EM_UAFChooser;
    
    	ChooserDocumentArgs.OnGetDocumentBreadcrumbTrail = Workspace::FOnGetDocumentBreadcrumbTrail::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext, TArray<TSharedPtr<Workspace::FWorkspaceBreadcrumb>>& OutBreadcrumbs)
    	{
    		if (UChooserTable* Chooser = InContext.Document.GetTypedObject<UChooserTable>())
    		{
    			while (Chooser)
    			{
    				const TSharedPtr<Workspace::FWorkspaceBreadcrumb>& GraphCrumb = OutBreadcrumbs.Add_GetRef(MakeShared<Workspace::FWorkspaceBreadcrumb>());
					GraphCrumb->OnGetLabel = Workspace::FWorkspaceBreadcrumb::FOnGetBreadcrumbLabel::CreateLambda([ChooserName = Chooser->GetFName()]{ return FText::FromName(ChooserName); });
    
					GraphCrumb->CanSave = Workspace::FWorkspaceBreadcrumb::FCanSaveBreadcrumb::CreateLambda(
						[Chooser]
						{
							return Chooser->GetPackage()->IsDirty();
						}
					);
    
					TWeakPtr<Workspace::IWorkspaceEditor> WeakWorkspaceEditor = InContext.WorkspaceEditor;
					GraphCrumb->OnClicked = Workspace::FWorkspaceBreadcrumb::FOnBreadcrumbClicked::CreateLambda(
						[WeakWorkspaceEditor, Chooser]
						{
							if (const TSharedPtr<Workspace::IWorkspaceEditor> SharedWorkspaceEditor = WeakWorkspaceEditor.Pin())
							{
								FWorkspaceOutlinerItemExport ChooserAssetExport;
								MakeChooserExport(Chooser, ChooserAssetExport);
								SharedWorkspaceEditor->OpenExports({ChooserAssetExport});
							}
						}
					);
					Chooser = Cast<UChooserTable>(Chooser->GetOuter());
    			}
    		}
    	});
    
    	ChooserDocumentArgs.OnGetTabIcon = Workspace::FOnGetTabIcon::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext)
    	{
			return UE::ChooserEditor::FChooserEditorStyle::Get().GetBrush("ChooserEditor.ChooserTableIconSmall");
    	});
    	
	WorkspaceEditorModule.RegisterObjectDocumentType(UChooserTable::StaticClass()->GetClassPathName(), ChooserDocumentArgs);
	WorkspaceEditorModule.RegisterObjectDocumentType(UUAFAnimChooserTable::StaticClass()->GetClassPathName(), ChooserDocumentArgs);
	
	class FChooserOutlinerItemDetails : public Workspace::IWorkspaceOutlinerItemDetails
	{
	public:
		virtual ~FChooserOutlinerItemDetails() override = default;
		
		virtual FString GetDisplayString(const FWorkspaceOutlinerItemExport& Export) const
		{			
			if (const FUAFChooserOutlinerItemData* Data = Export.GetData().GetPtr<FUAFChooserOutlinerItemData>())
			{
				return Data->bIsNestedChooser ? Data->ChooserPath.GetSubPathString() : Data->ChooserPath.GetAssetName(); 
			}
			return "";
		}
		
		virtual FSlateColor GetItemColor(const FWorkspaceOutlinerItemExport& Export) const override
		{
			if (const FUAFChooserOutlinerItemData* Data = Export.GetData().GetPtr<FUAFChooserOutlinerItemData>())
			{
				if (Data->bIsNestedChooser)
				{
					return EStyleColor::AccentPink;
				}
				return EStyleColor::AccentBlue;
			}
			
			return FSlateColor::UseForeground();
		}
		
		virtual const FSlateBrush* GetItemIcon(const FWorkspaceOutlinerItemExport& Export) const override
		{
			if (const FUAFChooserOutlinerItemData* Data = Export.GetData().GetPtr<FUAFChooserOutlinerItemData>())
			{
				if (Data->bIsNestedChooser)
				{
					return UE::ChooserEditor::FChooserEditorStyle::Get().GetBrush("ChooserEditor.NestedChooserIcon");
				}
				return UE::ChooserEditor::FChooserEditorStyle::Get().GetBrush("ChooserEditor.ChooserTableIconSmall");
			}
			
			return nullptr;
		}
	
		virtual bool HandleDoubleClick(const FToolMenuContext& ToolMenuContext) const override
		{
			const UWorkspaceItemMenuContext* WorkspaceItemContext = ToolMenuContext.FindContext<UWorkspaceItemMenuContext>();
			const UAssetEditorToolkitMenuContext* AssetEditorContext = ToolMenuContext.FindContext<UAssetEditorToolkitMenuContext>(); 
			if (WorkspaceItemContext && AssetEditorContext)
			{				
				if(const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorContext->Toolkit.Pin()))
				{
					const uint32 NumSelectedExports = WorkspaceItemContext->SelectedExports.Num();				
					if (NumSelectedExports == 1)
					{
						const FWorkspaceOutlinerItemExport& SelectedExport = WorkspaceItemContext->SelectedExports[0].GetResolvedExport();
						
						if (const FUAFChooserOutlinerItemData* Data = SelectedExport.GetData().GetPtr<FUAFChooserOutlinerItemData>())
						{
							WorkspaceEditor->OpenExports({SelectedExport});
							return true;
						}
					}					
				}			
			}
	
			return false;
		}
		
	};
	
	TSharedPtr<FChooserOutlinerItemDetails> ChooserItemDetails = MakeShareable<FChooserOutlinerItemDetails>(new FChooserOutlinerItemDetails());
	WorkspaceEditorModule.RegisterWorkspaceItemDetails(Workspace::FOutlinerItemDetailsId(FUAFChooserOutlinerItemData::StaticStruct()->GetFName()), StaticCastSharedPtr<UE::Workspace::IWorkspaceOutlinerItemDetails>(ChooserItemDetails));	
}

void FModule::ShutdownModule()
{

	if (UObjectInitialized())
	{
		if(Workspace::IWorkspaceEditorModule* WorkspaceEditorModule = FModuleManager::Get().GetModulePtr<Workspace::IWorkspaceEditorModule>("WorkspaceEditor"))
		{
			WorkspaceEditorModule->UnregisterObjectDocumentType(UChooserTable::StaticClass()->GetClassPathName());
			WorkspaceEditorModule->UnregisterObjectDocumentType(UUAFAnimChooserTable::StaticClass()->GetClassPathName());
			WorkspaceEditorModule->UnregisterWorkspaceItemDetails(Workspace::FOutlinerItemDetailsId(FUAFChooserOutlinerItemData::StaticStruct()->GetFName()));
		}
	
		if( Editor::IAnimNextEditorModule* AnimNextEditorModule = FModuleManager::Get().GetModulePtr<Editor::IAnimNextEditorModule>("UAFEditor"))
		{
			AnimNextEditorModule->RemoveWorkspaceSupportedAssetClass(UUAFAnimChooserTable::StaticClass()->GetClassPathName());
		}
	}
}
	
}

IMPLEMENT_MODULE(UE::UAF::ChooserEditor::FModule, UAFChooserEditor);

#undef LOCTEXT_NAMESPACE
