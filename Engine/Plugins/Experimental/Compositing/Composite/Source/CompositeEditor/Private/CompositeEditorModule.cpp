// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeEditorModule.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "EngineAnalytics.h"
#include "Framework/Notifications/NotificationManager.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "CompositeActor.h"
#include "CompositeEditorCommands.h"
#include "CompositeEditorStyle.h"
#include "PropertyEditorModule.h"
#include "Customizations/CompositeLayerPlateCustomization.h"
#include "Customizations/CompositeLayerShadowReflectionCustomization.h"
#include "Layers/CompositeLayerPlate.h"
#include "Layers/CompositeLayerShadowReflection.h"
#include "UI/SCompositeEditorPanel.h"

#define LOCTEXT_NAMESPACE "CompositeEditorModule"

DEFINE_LOG_CATEGORY(LogCompositeEditor);

void FCompositeEditorModule::StartupModule()
{
	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FCompositeEditorModule::OnPostEngineInit);

	FCompositeEditorCommands::Register();
	FCompositeEditorStyle::Register();
	
	RegisterTabSpawners();
	RegisterCustomizations();
}

void FCompositeEditorModule::ShutdownModule()
{
	UnregisterCustomizations();
	UnregisterTabSpawners();

	FCompositeEditorCommands::Unregister();
	FCompositeEditorStyle::Unregister();
	
	if (GEditor != nullptr)
	{
		GEditor->OnLevelActorAdded().RemoveAll(this);
	}
}

void FCompositeEditorModule::OnPostEngineInit()
{
	if (GEditor)
	{
		GEditor->OnLevelActorAdded().AddRaw(this, &FCompositeEditorModule::OnLevelActorAdded);
	}
}

void FCompositeEditorModule::OnLevelActorAdded(AActor* InActor)
{
	if (!InActor || InActor->HasAnyFlags(RF_Transient) || !InActor->IsA<ACompositeActor>())
	{
		return;
	}

	UWorld* World = InActor->GetWorld();
	if (!IsValid(World))
	{
		return;
	}

	int32 CompositeActorCount = 0;
	for (TActorIterator<ACompositeActor> It(World); It; ++It)
	{
		CompositeActorCount++;

		if (CompositeActorCount > 1)
		{
			ACompositeActor* CompositeActor = Cast<ACompositeActor>(InActor);
			if (IsValid(CompositeActor))
			{
				CompositeActor->SetEnabled(false);

				UE_LOG(LogCompositeEditor, Warning, TEXT("No more than one composite actor should be enabled at the same time, disabling."));
			}
			break;
		}
	}

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.Composite.AddCompositeActorToLevel"));
	}
}

void FCompositeEditorModule::RegisterTabSpawners()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");

	OnTabManagerChangedDelegateHandle = LevelEditorModule.OnTabManagerChanged().AddLambda([this]()
	{
		SCompositeEditorPanel::RegisterTabSpawner();
	});
}

void FCompositeEditorModule::UnregisterTabSpawners()
{
	SCompositeEditorPanel::UnregisterTabSpawner();

	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	LevelEditorModule.OnTabManagerChanged().Remove(OnTabManagerChangedDelegateHandle);
}

void FCompositeEditorModule::RegisterCustomizations()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomClassLayout(
		UCompositeLayerPlate::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FCompositeLayerPlateCustomization::MakeInstance)
	);

	PropertyModule.RegisterCustomClassLayout(
		UCompositeLayerShadowReflection::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FCompositeLayerShadowReflectionCustomization::MakeInstance)
	);
}

void FCompositeEditorModule::UnregisterCustomizations()
{
	if (UObjectInitialized() && !IsEngineExitRequested())
	{
		if (FPropertyEditorModule* PropertyModule = FModuleManager::Get().GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			PropertyModule->UnregisterCustomClassLayout(UCompositeLayerPlate::StaticClass()->GetFName());
			PropertyModule->UnregisterCustomClassLayout(UCompositeLayerShadowReflection::StaticClass()->GetFName());
		}
	}
}

IMPLEMENT_MODULE(FCompositeEditorModule, CompositeEditor)

#undef LOCTEXT_NAMESPACE
