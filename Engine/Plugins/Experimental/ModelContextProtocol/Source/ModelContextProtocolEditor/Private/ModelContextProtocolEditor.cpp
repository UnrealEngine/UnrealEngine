// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolEditor.h"
#include "ModelContextProtocolEditorToolLibrary.h"
#include "ModelContextProtocolModalDialogPump.h"
#include "ModelContextProtocolSettingsCustomization.h"

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolLibrary.h"

#include "CoreGlobals.h"
#include "KismetCompilerModule.h"
#include "PropertyEditorModule.h"
#include "UObject/UObjectBase.h"

#define LOCTEXT_NAMESPACE "FModelContextProtocolEditorModule"

FModelContextProtocolEditorModule::FModelContextProtocolEditorModule() = default;
FModelContextProtocolEditorModule::~FModelContextProtocolEditorModule() = default;

void FModelContextProtocolEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyEditorModule.RegisterCustomClassLayout(
		UModelContextProtocolSettings::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FModelContextProtocolSettingsCustomization::MakeInstance));
	PropertyEditorModule.NotifyCustomizationModuleChanged();

	IKismetCompilerInterface& KismetCompilerModule = FModuleManager::LoadModuleChecked<IKismetCompilerInterface>(KISMET_COMPILER_MODULENAME);
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolToolLibrary::StaticClass(), UModelContextProtocolToolLibraryBlueprint::StaticClass());
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolEditorToolLibrary::StaticClass(), UModelContextProtocolEditorToolLibraryBlueprint::StaticClass());

	ModalDialogPump = MakeUnique<FModelContextProtocolModalDialogPump>(&FModelContextProtocolEditorModule::TickServerDuringModalLoop);
}

void FModelContextProtocolEditorModule::TickServerDuringModalLoop(float DeltaTime)
{
	// Not cached: the runtime module can destroy or replace the server at any time.
	if (IModelContextProtocolModule* ModelContextProtocolModule = IModelContextProtocolModule::Get())
	{
		if (FModelContextProtocolServer* Server = ModelContextProtocolModule->GetServer())
		{
			Server->TickDuringModalLoop(DeltaTime);
		}
	}
}

void FModelContextProtocolEditorModule::ShutdownModule()
{
	ModalDialogPump.Reset();

	if (UObjectInitialized() && !IsEngineExitRequested() && FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyEditorModule.UnregisterCustomClassLayout(UModelContextProtocolSettings::StaticClass()->GetFName());
		PropertyEditorModule.NotifyCustomizationModuleChanged();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FModelContextProtocolEditorModule, ModelContextProtocolEditor)
