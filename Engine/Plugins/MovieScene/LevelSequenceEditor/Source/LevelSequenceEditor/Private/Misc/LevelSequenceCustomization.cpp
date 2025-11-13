// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/LevelSequenceCustomization.h"

#include "ClassViewerModule.h"
#include "Engine/LevelStreaming.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "ISequencer.h"
#include "ISequencerModule.h"
#include "LevelSequenceDirector.h"
#include "LevelSequenceEditorCommands.h"
#include "LevelSequenceFBXInterop.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MVVM/Extensions/IObjectBindingExtension.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/ObjectBindingModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "ScopedTransaction.h"
#include "SequencerCommands.h"
#include "SequencerUtilities.h"
#include "MovieSceneBindingReferences.h"
#include "Bindings/MovieSceneSpawnableBinding.h"
#include "ClassViewerFilter.h"

#define LOCTEXT_NAMESPACE "LevelSequenceCustomization"

namespace UE::Sequencer
{

void FLevelSequenceCustomization::AddCustomization(TUniquePtr<ISequencerCustomization> NewCustomization)
{
	AdditionalCustomizations.Add(MoveTemp(NewCustomization));
}

void FLevelSequenceCustomization::RegisterSequencerCustomization(FSequencerCustomizationBuilder& Builder)
{
	WeakSequencer = Builder.GetSequencer().AsShared();

	BindActionMenuCommands();

	FSequencerCustomizationInfo Customization;
	Customization.ActionsMenuExtender = CreateActionsMenuExtender();
	Customization.OnBuildObjectBindingContextMenu = FOnGetSequencerMenuExtender::CreateRaw(this, &FLevelSequenceCustomization::CreateObjectBindingContextMenuExtender);
	Customization.OnBuildSidebarMenu = FOnGetSequencerMenuExtender::CreateRaw(this, &FLevelSequenceCustomization::CreateObjectBindingSidebarMenuExtender);
	Builder.AddCustomization(Customization);

	for(TUniquePtr<ISequencerCustomization>& ExternalCustomization : AdditionalCustomizations)
	{
		ExternalCustomization->RegisterSequencerCustomization(Builder);
	}	
}

void FLevelSequenceCustomization::UnregisterSequencerCustomization()
{
	for(TUniquePtr<ISequencerCustomization>& ExternalCustomization : AdditionalCustomizations)
	{
		ExternalCustomization->UnregisterSequencerCustomization();
	}

	ActionsMenuCommandList = nullptr;
	WeakSequencer = nullptr;
}

void FLevelSequenceCustomization::BindActionMenuCommands()
{
	const FLevelSequenceEditorCommands& Commands = FLevelSequenceEditorCommands::Get();

	ActionsMenuCommandList = MakeShared<FUICommandList>().ToSharedPtr();

	ActionsMenuCommandList->MapAction(
		Commands.ImportFBX,
		FExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::ImportFBX),
		FCanExecuteAction::CreateLambda([] { return true; }));

	ActionsMenuCommandList->MapAction(
		Commands.ExportFBX,
		FExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::ExportFBX),
		FCanExecuteAction::CreateLambda([] { return true; }));

	constexpr int32 MinSectionsRequiredForSnapping = 1;
	ActionsMenuCommandList->MapAction(
		Commands.SnapSectionsToTimelineUsingSourceTimecode,
		FExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::SnapSectionsToTimelineUsingSourceTimecode),
		FCanExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::DoesMovieSceneHaveEnoughSectionsSelected, MinSectionsRequiredForSnapping));

	constexpr int32 MinSectionsRequiredForSyncing = 2;
	ActionsMenuCommandList->MapAction(
		Commands.SyncSectionsUsingSourceTimecode,
		FExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::SyncSectionsUsingSourceTimecode),
		FCanExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::DoesMovieSceneHaveEnoughSectionsSelected, MinSectionsRequiredForSyncing));

	ActionsMenuCommandList->MapAction(
		Commands.FixActorReferences,
		FExecuteAction::CreateRaw(this, &FLevelSequenceCustomization::FixActorReferences));
}

TSharedPtr<FExtender> FLevelSequenceCustomization::CreateActionsMenuExtender()
{
	TSharedPtr<FExtender> ActionsMenuExtender = MakeShared<FExtender>();

	ActionsMenuExtender->AddMenuExtension(
		"SequenceOptions", EExtensionHook::First, ActionsMenuCommandList,
		FMenuExtensionDelegate::CreateLambda([](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.AddMenuEntry(FLevelSequenceEditorCommands::Get().ImportFBX);
				MenuBuilder.AddMenuEntry(FLevelSequenceEditorCommands::Get().ExportFBX);
			}));

	ActionsMenuExtender->AddMenuExtension(
		"Transform", EExtensionHook::After, ActionsMenuCommandList,
		FMenuExtensionDelegate::CreateLambda([](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.AddMenuEntry(FLevelSequenceEditorCommands::Get().SnapSectionsToTimelineUsingSourceTimecode);
				MenuBuilder.AddMenuEntry(FLevelSequenceEditorCommands::Get().SyncSectionsUsingSourceTimecode);
			}));

	ActionsMenuExtender->AddMenuExtension(
		"Bindings", EExtensionHook::First, ActionsMenuCommandList,
		FMenuExtensionDelegate::CreateLambda([this](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.AddMenuEntry(FLevelSequenceEditorCommands::Get().FixActorReferences);
			}));

	return ActionsMenuExtender;
}

void FLevelSequenceCustomization::ImportFBX()
{
	FLevelSequenceFBXInterop Interop(WeakSequencer.Pin().ToSharedRef());
	Interop.ImportFBX();
}

void FLevelSequenceCustomization::ExportFBX()
{
	FLevelSequenceFBXInterop Interop(WeakSequencer.Pin().ToSharedRef());
	Interop.ExportFBX();
}

void FLevelSequenceCustomization::SnapSectionsToTimelineUsingSourceTimecode()
{
	if (const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin())
	{
		TArray<UMovieSceneSection*> Sections;
		Sequencer->GetSelectedSections(Sections);
		FSequencerUtilities::SnapSectionsToTimelineUsingSourceTimecode(Sequencer.ToSharedRef(), Sections);
	}
}

void FLevelSequenceCustomization::SyncSectionsUsingSourceTimecode()
{
	if (const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin())
	{
		TArray<UMovieSceneSection*> Sections;
		Sequencer->GetSelectedSections(Sections);
		FSequencerUtilities::SyncSectionsUsingSourceTimecode(Sequencer.ToSharedRef(), Sections);
	}
}

bool FLevelSequenceCustomization::DoesMovieSceneHaveEnoughSectionsSelected(int32 MinSectionCount)
{
	const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	if (!Sequencer)
	{
		return false;
	}

	TArray<UMovieSceneSection*> SelectedSections;
	Sequencer->GetSelectedSections(SelectedSections);

	return (SelectedSections.Num() >= MinSectionCount);
}

void FLevelSequenceCustomization::FixActorReferences()
{
	if (const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin())
	{
		FSequencerUtilities::FixActorReferences(Sequencer.ToSharedRef());
	}
}

TSharedPtr<FExtender> FLevelSequenceCustomization::CreateObjectBindingContextMenuExtender(FViewModelPtr InViewModel)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();
	TSharedPtr<FObjectBindingModel> ObjectBindingModel = InViewModel->CastThisShared<FObjectBindingModel>();
	Extender->AddMenuExtension(
			"ObjectBindingActions", EExtensionHook::Before, nullptr,
			FMenuExtensionDelegate::CreateRaw(this, &FLevelSequenceCustomization::ExtendObjectBindingContextMenu, ObjectBindingModel));
	return Extender.ToSharedPtr();
}

void FLevelSequenceCustomization::ExtendObjectBindingContextMenu(FMenuBuilder& MenuBuilder, TSharedPtr<FObjectBindingModel> ObjectBindingModel)
{
	TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	TSharedPtr<FSequencerEditorViewModel> EditorViewModel = Sequencer->GetViewModel();

	FGuid ObjectBindingID = ObjectBindingModel->GetObjectGuid();
	UMovieSceneSequence* Sequence = Sequencer->GetFocusedMovieSceneSequence();
	UMovieScene* MovieScene = Sequence->GetMovieScene();

	if (!MovieScene || !ObjectBindingID.IsValid())
	{
		return;
	}
	bool bShowConvert = true;

	if (FMovieScenePossessable* Possessable = MovieScene->FindPossessable(ObjectBindingID))
	{
		// We can't convert sub-objects to different binding types for now.
		if (Possessable->GetParent().IsValid())
		{
			bShowConvert = false;
		}
		bool bCustomBinding = false;
		bool bMultipleBindings = false;
		UObject* ResolutionContext = MovieSceneHelpers::GetResolutionContext(Sequence, ObjectBindingID, Sequencer->GetFocusedTemplateID(), Sequencer->GetSharedPlaybackState());

		if (const FMovieSceneBindingReferences* BindingReferences = Sequence->GetBindingReferences())
		{
			bCustomBinding = Algo::AnyOf(BindingReferences->GetReferences(ObjectBindingID), [](const FMovieSceneBindingReference& Reference) { return Reference.CustomBinding; });
			bMultipleBindings = BindingReferences->GetReferences(ObjectBindingID).Num() > 1;
			UE::UniversalObjectLocator::FResolveParams LocatorResolveParams(ResolutionContext);
			FMovieSceneBindingResolveParams BindingResolveParams{ Sequence, ObjectBindingID, Sequencer->GetFocusedTemplateID(), ResolutionContext };

			// Can convert to possessable
			int32 BindingIndex = 0;
			bool bAnyValidConversions = false;
			if (Algo::AnyOf(BindingReferences->GetReferences(ObjectBindingID), [&BindingIndex, Sequencer](const FMovieSceneBindingReference& BindingReference) {
				return FSequencerUtilities::CanConvertToPossessable(Sequencer.ToSharedRef(), BindingReference.ID, BindingIndex++);
				}))
			{
				bAnyValidConversions = true;
			}
			else
			{
				TArrayView<const TSubclassOf<UMovieSceneCustomBinding>> PrioritySortedCustomBindingTypes = Sequencer->GetSupportedCustomBindingTypes();
				for (const TSubclassOf<UMovieSceneCustomBinding>& CustomBindingType : PrioritySortedCustomBindingTypes)
				{
					BindingIndex = 0;
					if (Algo::AllOf(BindingReferences->GetReferences(ObjectBindingID), [&BindingIndex, &CustomBindingType, Sequencer](const FMovieSceneBindingReference& BindingReference)
						{
							return FSequencerUtilities::CanConvertToCustomBinding(Sequencer.ToSharedRef(), BindingReference.ID, CustomBindingType, BindingIndex++);
						}))
					{
						bAnyValidConversions = true;
						break;
					}
				}
			}
			if (!bAnyValidConversions)
			{
				bShowConvert = false;
			}
		}

		// Regular possessable
		if (!bCustomBinding)
		{
			// Regular possessable
			// We don't add anything here, but the extension will
			MenuBuilder.BeginSection("Possessable");
			MenuBuilder.EndSection();
		}
		else
		{
			MenuBuilder.BeginSection("CustomBinding");
			bool bCustomSpawnable = MovieSceneHelpers::SupportsObjectTemplate(Sequence, ObjectBindingID, Sequencer->GetSharedPlaybackState());
			// Check for custom binding types

			if (bCustomSpawnable)
			{
				MenuBuilder.AddMenuEntry(FSequencerCommands::Get().SaveCurrentSpawnableState);

				if (!bMultipleBindings)
				{
					MenuBuilder.AddSubMenu(
						LOCTEXT("ChangeClassLabel", "Change Class"),
						LOCTEXT("ChangeClassTooltip", "Change the class (object template) that this spawns from"),
						FNewMenuDelegate::CreateLambda([this](FMenuBuilder& MenuBuilder)
						{
							const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
							if (!Sequencer.IsValid())
							{
								return;
							}

							UMovieSceneSequence* Sequence = Sequencer->GetFocusedMovieSceneSequence();

							TArray<FSequencerChangeBindingInfo> Bindings;
							const FMovieSceneBindingReferences* BindingReferences = Sequence->GetBindingReferences();
							for (TViewModelPtr<IObjectBindingExtension> ObjectBindingNode : Sequencer->GetViewModel()->GetSelection()->Outliner.Filter<IObjectBindingExtension>())
							{
								int32 BindingIndex = 0;
								for (const FMovieSceneBindingReference& Reference : BindingReferences->GetReferences(ObjectBindingNode->GetObjectGuid()))
								{
									Bindings.Add({ Reference.ID, BindingIndex++ });
								}
							}

							FSequencerUtilities::AddChangeClassMenu(MenuBuilder, Sequencer.ToSharedRef(), Bindings, TFunction<void()>());
						}));
				}
			}

			MenuBuilder.EndSection();
		}
	}
	
	if (bShowConvert)
	{
		// We don't add anything here, but the extension will
		MenuBuilder.BeginSection("ConvertBinding");
		MenuBuilder.EndSection();
	}

	MenuBuilder.BeginSection("Import/Export", LOCTEXT("ImportExportMenuSectionName", "Import/Export"));

	MenuBuilder.AddMenuEntry(
		LOCTEXT("ImportFBX", "Import..."),
		LOCTEXT("ImportFBXTooltip", "Import FBX animation to this object"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this] {
				const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
				if (!Sequencer.IsValid())
				{
					return;
				}
				
				FLevelSequenceFBXInterop Interop(Sequencer.ToSharedRef());
					Interop.ImportFBXOntoSelectedNodes();
				})
		));

	MenuBuilder.AddMenuEntry(
		LOCTEXT("ExportFBX", "Export..."),
		LOCTEXT("ExportFBXTooltip", "Export FBX animation from this object"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this] {
				const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
				if (!Sequencer.IsValid())
				{
					return;
				}
				
				FLevelSequenceFBXInterop Interop(Sequencer.ToSharedRef());
					Interop.ExportFBX();
				})
		));

	MenuBuilder.EndSection();
}

TSharedPtr<FExtender> FLevelSequenceCustomization::CreateObjectBindingSidebarMenuExtender(FViewModelPtr InViewModel)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();
	
	TSharedPtr<FObjectBindingModel> ObjectBindingModel = InViewModel->CastThisShared<FObjectBindingModel>();
	
	Extender->AddMenuExtension(TEXT("ObjectBindingActions"), EExtensionHook::Before, nullptr,
		FMenuExtensionDelegate::CreateRaw(this, &FLevelSequenceCustomization::ExtendObjectBindingSidebarMenu, ObjectBindingModel));
	
	return Extender.ToSharedPtr();
}

void FLevelSequenceCustomization::ExtendObjectBindingSidebarMenu(FMenuBuilder& MenuBuilder, TSharedPtr<FObjectBindingModel> ObjectBindingModel)
{
	ExtendObjectBindingContextMenu(MenuBuilder, ObjectBindingModel);
}

} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE
