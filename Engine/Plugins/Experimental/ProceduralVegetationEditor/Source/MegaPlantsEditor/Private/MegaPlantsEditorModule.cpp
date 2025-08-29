// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantsEditorModule.h"
#include "ContentBrowserMenuContexts.h"
#include "FabWorkflowFactoryRegistry.h"
#include "LevelEditor.h"
#include "MegaPlantLink.h"
#include "PCGModule.h"
#include "Importer/MegaPlantImportWorkflowFactory.h"
#include "Modules/ModuleManager.h"
#include "MegaPlantEditorCommands.h"
#include "PCGMegaPlantData.h"
#include "Selection.h"
#include "Animation/SkeletalMeshActor.h"
#include "Visualizations/PCGMegaPlantDataVisualization.h"
#include "Engine/StaticMeshActor.h"
#include "ToolMenus.h"
#include "ToolMenuContext.h"
#include "ToolMenuDelegates.h"
#include "ToolMenuSection.h"
#include "GameFramework/Actor.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Templates/SharedPointer.h"

#define LOCTEXT_NAMESPACE "MegaPlantsEditorModule"

DEFINE_LOG_CATEGORY(LogMegaPlantsEditor);

void FMegaPlantsEditorModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
	RegisterMenus();
	FMegaPlantEditorCommands::Register();
	RegisterLevelEditorMenuExtension();

	// Visualizations
	FPCGDataVisualizationRegistry& DataVisRegistry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
	DataVisRegistry.RegisterPCGDataVisualization(UPCGMegaPlantData::StaticClass(), MakeUnique<const FPCGMegaPlantDataVisualization>());

	// FAB
	MegaPlantsImportWorkflowFactory = MakeShared<FMegaPlantImportWorkflowFactory>();
	FFabWorkflowFactoryRegistry::RegisterFactory(MegaPlantsImportWorkflowFactory);
}

void FMegaPlantsEditorModule::ShutdownModule()
{
	UnregisterLevelEditorMenuExtension();
	FMegaPlantEditorCommands::Unregister();
	FFabWorkflowFactoryRegistry::UnregisterFactory(MegaPlantsImportWorkflowFactory);
}

void FMegaPlantsEditorModule::RegisterMenus()
{
	// Allows cleanup when module unloads.
	FToolMenuOwnerScoped OwnerScoped(this);
	
	// Extend the content browser context menu for static meshes and skeletal meshes
	auto AddToContextMenuSection = [this](FToolMenuSection& Section)
	{
		Section.AddDynamicEntry("Open in MegaPlants", FNewToolMenuSectionDelegate::CreateLambda(
			[this](FToolMenuSection& InSection)
			{
				if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InSection))
				{
					{
						const TAttribute<FText> Label = LOCTEXT("Mesh_OpenInMegaPlantEditor", "Open in MegaPlants editor");
						const TAttribute<FText> ToolTip = LOCTEXT("Mesh_OpenInMegaPlantEditor", "Open the mesh in the MegaPlant editor.");
						const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit");

						FToolUIAction UIAction;
						UIAction.ExecuteAction = FToolMenuExecuteAction::CreateRaw(this, &FMegaPlantsEditorModule::ExecuteOpenInMegaPlants);
						UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateRaw(this, &FMegaPlantsEditorModule::CanExecuteOpenInMegaPlants);
						UIAction.IsActionVisibleDelegate = FToolMenuIsActionButtonVisible::CreateRaw(this, &FMegaPlantsEditorModule::CanExecuteOpenInMegaPlants);
						
						InSection.AddMenuEntry("Mesh_OpenInMegaPlantsEditor", Label, ToolTip, Icon, UIAction);
					}
				}
			}));
	};

	UToolMenu* StaticMeshMenu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UStaticMesh::StaticClass());
	FToolMenuSection& StaticMeshSection = StaticMeshMenu->FindOrAddSection("GetAssetActions");
	AddToContextMenuSection(StaticMeshSection);

	UToolMenu* SkeletalMeshMenu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(USkeletalMesh::StaticClass());
	FToolMenuSection& SkeletalMeshSection = SkeletalMeshMenu->FindOrAddSection("GetAssetActions");
	AddToContextMenuSection(SkeletalMeshSection);

	UToolMenu* SkeletonMenu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(USkeleton::StaticClass());
	FToolMenuSection& SkeletonSection = SkeletonMenu->FindOrAddSection("GetAssetActions");
	AddToContextMenuSection(SkeletonSection);
}

void FMegaPlantsEditorModule::ExecuteOpenInMegaPlants(const FToolMenuContext& InContext)
{
	if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext))
	{
		const TArray<UObject*> &Objects = Context->LoadSelectedObjects<UObject>();
		
		for (auto Iterator = Objects.CreateConstIterator(); Iterator; ++Iterator)
		{
			if (UMegaPlant* MegaPlant = GetMegaPlantFromAsset(*Iterator))
			{
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset( MegaPlant );
			}
		}
	}
}

bool FMegaPlantsEditorModule::CanExecuteOpenInMegaPlants(const FToolMenuContext& InContext)
{
	if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext))
	{
		const TArray<UObject*> &Objects = Context->LoadSelectedObjects<UObject>();
		
		for (auto Iterator = Objects.CreateConstIterator(); Iterator; ++Iterator)
		{
			if (GetMegaPlantFromAsset(*Iterator))
			{
				return true;
			}
		}
	}

	return false;
}

void FMegaPlantsEditorModule::RegisterLevelEditorMenuExtension()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked< FLevelEditorModule >( "LevelEditor" );
	TArray< FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors >& CBMenuExtenderDelegates = LevelEditorModule.GetAllLevelViewportContextMenuExtenders();

	CBMenuExtenderDelegates.Add( FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors::CreateStatic( &FMegaPlantsEditorModule::OnExtendLevelEditorActorSelectionMenu ) );
	LevelEditorExtenderDelegateHandle = CBMenuExtenderDelegates.Last().GetHandle();
}

void FMegaPlantsEditorModule::UnregisterLevelEditorMenuExtension()
{
	if ( LevelEditorExtenderDelegateHandle.IsValid() && FModuleManager::Get().IsModuleLoaded( "LevelEditor" ) )
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked< FLevelEditorModule >( "LevelEditor" );
		TArray< FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors >& CBMenuExtenderDelegates = LevelEditorModule.GetAllLevelViewportContextMenuExtenders();

		CBMenuExtenderDelegates.RemoveAll([ this ]( const FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors& Delegate )
		{
			return Delegate.GetHandle() == LevelEditorExtenderDelegateHandle;
		});
	}
}

TSharedRef<FExtender> FMegaPlantsEditorModule::OnExtendLevelEditorActorSelectionMenu(const TSharedRef<FUICommandList> InCommandList, TArray<AActor*> InSelectedActors)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();

	bool bShouldExtendActorActions = false;

	for ( AActor* Actor : InSelectedActors )
	{
		if (UMegaPlant* MegaPlant = GetMegaPlantFromActor(Actor))
		{
			bShouldExtendActorActions = true;
		}

		if ( bShouldExtendActorActions )
		{
			break;
		}
	}

	if ( bShouldExtendActorActions )
	{
		// Add the MegaPlant actions
		Extender->AddMenuExtension("ActorGeneral", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateLambda(
			[InSelectedActors](FMenuBuilder& MenuBuilder)
		{
			FUIAction Action_OpenInMegaPlant(FExecuteAction::CreateStatic(&FMegaPlantsEditorModule::ExecuteOpenInMegaPlantsOnSelectedActors));

			MenuBuilder.AddMenuEntry(
				LOCTEXT("MenuExtensionOpenInMegaPlantsEditor", "Open in MegaPlants editor"),
				LOCTEXT("MenuExtensionOpenInMegaPlantsEditor_Tooltip", "Open mesh in MegaPlants editor"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
				Action_OpenInMegaPlant,
				NAME_None,
				EUserInterfaceActionType::Button);
		}));
	}

	return Extender;
}

void FMegaPlantsEditorModule::ExecuteOpenInMegaPlantsOnSelectedActors()
{
	// Create an array of actors to consider
	TArray<UObject*> SelectedActors;
	GEditor->GetSelectedActors()->GetSelectedObjects(AActor::StaticClass(), /*out*/ SelectedActors);
	
	for (UObject* SelectedObject : SelectedActors)
	{
		if (AActor* SelectedActor = Cast<AActor>(SelectedObject))
		{
			if(UMegaPlant* MegaPlant = GetMegaPlantFromActor(SelectedActor))
			{
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset( MegaPlant );
			}
		}
	}
}

UMegaPlant* FMegaPlantsEditorModule::GetMegaPlantFromAsset(UObject* InObject)
{
	if (IInterface_AssetUserData* IAssetUserData = Cast<IInterface_AssetUserData>(InObject))
	{
		const UMegaPlantLink* Data = IAssetUserData->GetAssetUserData<UMegaPlantLink>();

		if (Data && Data->Source)
		{
			return Data->Source;
		}
	}

	return nullptr;
}

UMegaPlant* FMegaPlantsEditorModule::GetMegaPlantFromActor(AActor* InActor)
{
	if (const AStaticMeshActor* StaticMeshActor = Cast<AStaticMeshActor>(InActor))
	{
		if (StaticMeshActor && StaticMeshActor->GetStaticMeshComponent())
		{
			if (UStaticMesh* StaticMesh = StaticMeshActor->GetStaticMeshComponent()->GetStaticMesh())
			{
				if (UMegaPlant* MegaPlant = GetMegaPlantFromAsset(StaticMesh))
				{
					return MegaPlant;
				}	
			}
		}
	}
	else if (const ASkeletalMeshActor* SkeletalMeshActor = Cast<ASkeletalMeshActor>(InActor))
	{
		if (SkeletalMeshActor && SkeletalMeshActor->GetSkeletalMeshComponent())
		{
			if (USkeletalMesh* Mesh = SkeletalMeshActor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset())
			{
				if (UMegaPlant* MegaPlant = GetMegaPlantFromAsset(Mesh))
				{
					return MegaPlant;
				}	
			}
		}
	}

	return nullptr;
}

IMPLEMENT_MODULE(FMegaPlantsEditorModule, MegaPlantsEditor)

#undef LOCTEXT_NAMESPACE
