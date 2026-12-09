// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Channels/MovieSceneVerseEventChannel.h"
#include "CoreEntityObjectSchema.h"
#include "Customizations/MovieSceneVerseEventCustomization.h"
#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "ISequencerModule.h"
#include "IStructureDetailsView.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "MovieSceneSequence.h"
#include "MovieSceneToolsModule.h"
#include "PropertyEditorModule.h"
#include "Scripting/MovieSceneScriptingVerseEvent.h"
#include "Scripting/MovieSceneVerseEventSectionExtensions.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "SequencerChannelInterface.h"
#include "ToolsetCore/ToolsetRegistration.h"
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

		VerseEventSectionToolsetRegistration.Emplace(UMovieSceneVerseEventSectionExtensions::StaticClass());

		// SequencerScripting only wraps its own channel types; this adds the Verse event channel to GetAllChannels and GetChannelsByType.
		VerseEventCustomChannelsGuid = UMovieSceneSectionExtensions::SetGetCustomChannelsFunction(
			[](UMovieSceneSection* Section, TSubclassOf<UMovieSceneScriptingChannel> ChannelType, TArray<UMovieSceneScriptingChannel*>& OutChannels)
			{
				const UClass* RequestedType = ChannelType.Get();
				if (!Cast<UMovieSceneVerseEventSection>(Section)
					|| (RequestedType && RequestedType != UMovieSceneScriptingChannel::StaticClass() && RequestedType != UMovieSceneScriptingVerseEventChannel::StaticClass()))
				{
					return false;
				}

				GetScriptingChannelsForChannel<FMovieSceneVerseEventChannel, UMovieSceneScriptingVerseEventChannel>(
					Section->GetChannelProxy(), Section->GetTypedOuter<UMovieSceneSequence>(), Section, OutChannels);

				// GetChannelsByType reports an unsupported type unless a callback claims the request.
				return RequestedType == UMovieSceneScriptingVerseEventChannel::StaticClass();
			});
	}

	virtual void ShutdownModule() override
	{
		UMovieSceneSectionExtensions::RemoveGetCustomChannelsFunction(VerseEventCustomChannelsGuid);
		VerseEventSectionToolsetRegistration.Reset();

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
	FGuid VerseEventCustomChannelsGuid;
	TOptional<UE::Toolset::FToolsetRegistration> VerseEventSectionToolsetRegistration;
};

IMPLEMENT_MODULE(FEntitySequencerEditorModule, EntitySequencerEditor)
