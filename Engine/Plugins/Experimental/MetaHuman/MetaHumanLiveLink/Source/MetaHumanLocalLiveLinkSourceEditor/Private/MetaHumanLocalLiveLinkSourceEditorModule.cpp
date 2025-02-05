// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoLiveLinkSourceSettings.h"
#include "MetaHumanVideoLiveLinkSourceCustomization.h"
#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"
#include "MetaHumanVideoBaseLiveLinkSubjectCust.h"
#include "MetaHumanAudioLiveLinkSourceSettings.h"
#include "MetaHumanAudioLiveLinkSourceCustomization.h"
#include "MetaHumanAudioBaseLiveLinkSubjectSettings.h"
#include "MetaHumanAudioBaseLiveLinkSubjectCust.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"



class FMetaHumanLocalLiveLinkSourceEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** StaticClass is not safe on shutdown, so we cache the name, and use this to unregister on shut down */
	TArray<FName> ClassesToUnregisterOnShutdown;
};

void FMetaHumanLocalLiveLinkSourceEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	// RegisterCustomClassLayout of base class last in order to ensure derived classes are applied first

	PropertyEditorModule.RegisterCustomClassLayout(UMetaHumanVideoLiveLinkSourceSettings::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanVideoLiveLinkSourceCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(UMetaHumanVideoLiveLinkSourceSettings::StaticClass()->GetFName());

	PropertyEditorModule.RegisterCustomClassLayout(UMetaHumanVideoBaseLiveLinkSubjectSettings::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanVideoBaseLiveLinkSubjectCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(UMetaHumanVideoBaseLiveLinkSubjectSettings::StaticClass()->GetFName());

	PropertyEditorModule.RegisterCustomClassLayout(UMetaHumanAudioLiveLinkSourceSettings::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanAudioLiveLinkSourceCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(UMetaHumanAudioLiveLinkSourceSettings::StaticClass()->GetFName());

	PropertyEditorModule.RegisterCustomClassLayout(UMetaHumanAudioBaseLiveLinkSubjectSettings::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanAudioBaseLiveLinkSubjectCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(UMetaHumanAudioBaseLiveLinkSubjectSettings::StaticClass()->GetFName());

	PropertyEditorModule.RegisterCustomClassLayout(UMetaHumanLocalLiveLinkSourceSettings::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanLocalLiveLinkSourceCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(UMetaHumanLocalLiveLinkSourceSettings::StaticClass()->GetFName());

	PropertyEditorModule.RegisterCustomClassLayout(UMetaHumanLocalLiveLinkSubjectSettings::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanLocalLiveLinkSubjectCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(UMetaHumanLocalLiveLinkSubjectSettings::StaticClass()->GetFName());
};

void FMetaHumanLocalLiveLinkSourceEditorModule::ShutdownModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	for (const FName& ClassToUnregisterOnShutdown : ClassesToUnregisterOnShutdown)
	{
		PropertyEditorModule.UnregisterCustomClassLayout(ClassToUnregisterOnShutdown);
	}
}

IMPLEMENT_MODULE(FMetaHumanLocalLiveLinkSourceEditorModule, MetaHumanLocalLiveLinkSourceEditor)
