// Copyright Epic Games, Inc. All Rights Reserved.

#include "Channels/MovieSceneVerseEventChannel.h"
#include "CoreEntityObjectSchema.h"
#include "Customizations/MovieSceneVerseEventCustomization.h"
#include "ISequencerModule.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "MovieSceneToolsModule.h"
#include "PropertyEditorModule.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "SequencerChannelInterface.h"
#include "TrackEditors/VerseEventTrackEditor.h"

class FEntitySequencerEditorModule 
	: public IModuleInterface
	, public IMovieSceneToolsKeyStructInstancedPropertyTypeCustomizer
{
public:

	virtual void StartupModule() override
	{
		Schema = MakeShared<UE::Sequencer::FCoreEntityObjectSchema>();
		ISequencerModule& SequencerModule = FModuleManager::Get().LoadModuleChecked<ISequencerModule>("Sequencer");
		SequencerModule.RegisterObjectSchema(Schema);

		if (GIsEditor)
		{
			VerseEventTrackCreateEditorHandle = SequencerModule.RegisterTrackEditor(FOnCreateTrackEditor::CreateStatic(&FVerseEventTrackEditor::CreateTrackEditor));

			FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.RegisterCustomPropertyTypeLayout(
					"MovieSceneVerseEventPayload", FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMovieSceneVerseEventCustomization::MakeInstance));

			SequencerModule.RegisterChannelInterface<FMovieSceneVerseEventChannel>();

			FMovieSceneToolsModule& ToolsModule = FMovieSceneToolsModule::Get();
			ToolsModule.RegisterKeyStructInstancedPropertyTypeCustomizer(this);
		}
	}

	virtual void ShutdownModule() override
	{
		if (ISequencerModule* SequencerModule = FModuleManager::GetModulePtr<ISequencerModule>("Sequencer"))
		{
			SequencerModule->UnregisterObjectSchema(Schema);

			SequencerModule->UnRegisterTrackEditor(VerseEventTrackCreateEditorHandle);
		}

		if (FMovieSceneToolsModule* ToolsModule = FModuleManager::GetModulePtr<FMovieSceneToolsModule>("MovieSceneTools"))
		{
			ToolsModule->UnregisterKeyStructInstancedPropertyTypeCustomizer(this);
		}

		if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{	
			PropertyModule->UnregisterCustomPropertyTypeLayout("MovieSceneVerseEventPayload");
		}
	}

	virtual void RegisterKeyStructInstancedPropertyTypeCustomization(TSharedRef<IStructureDetailsView> StructureDetailsView, TWeakObjectPtr<UMovieSceneSection> WeakOwningSection) override
	{
		UMovieSceneVerseEventSection* EventSection = Cast<UMovieSceneVerseEventSection>(WeakOwningSection.Get());
		StructureDetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout(
				"MovieSceneVerseEventPayload", FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMovieSceneVerseEventCustomization::MakeInstance, EventSection));
	}

	TSharedPtr<UE::Sequencer::FCoreEntityObjectSchema> Schema;
	FDelegateHandle VerseEventTrackCreateEditorHandle;
};

IMPLEMENT_MODULE(FEntitySequencerEditorModule, EntitySequencerEditor)
