// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamEditorModule.h"

#include "DetailsPanel/MediaStreamCustomization.h"
#include "MediaStream.h"
#include "MediaStreamEditorStyle.h"
#include "MediaStreamEditorToolbar.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"

void FMediaStreamEditorModule::StartupModule()
{
	FMediaStreamEditorStyle::Get();

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyModule.RegisterCustomClassLayout(UMediaStream::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&UE::MediaStreamEditor::FMediaStreamCustomization::MakeInstance));

	FMediaStreamEditorToolbar::Get().Integrate();
}

void FMediaStreamEditorModule::ShutdownModule()
{
	FMediaStreamEditorToolbar::Get().Disintegrate();
}

IMPLEMENT_MODULE(FMediaStreamEditorModule, MediaStreamEditor);
