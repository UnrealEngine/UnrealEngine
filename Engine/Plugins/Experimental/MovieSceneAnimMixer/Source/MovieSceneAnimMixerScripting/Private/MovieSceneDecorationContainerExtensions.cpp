// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneDecorationContainerExtensions.h"
#include "Decorations/IMovieSceneSectionProviderDecoration.h"
#include "Decorations/MovieSceneDecorationContainer.h"
#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "IMovieSceneModule.h"
#include "MovieSceneAnimMixerScriptingErrors.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "ISequencer.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "ScopedTransaction.h"
#include "Templates/SubclassOf.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneDecorationContainerExtensions)

#define LOCTEXT_NAMESPACE "MovieSceneDecorationContainerExtensions"

namespace UE::MovieScene::Private
{
	// Resolve the host section that owns the channels for this decoration.
	// Section-provider decorations (e.g. RootMotionTargetDecoration,
	// track-level RootMotionSettingsDecoration) own a dedicated host section.
	// Section-level decorations contribute channels to their outer section's
	// proxy, so the outer section is the host.
	static UMovieSceneSection* ResolveDecorationHostSection(UObject* Decoration)
	{
		if (!Decoration)
		{
			return nullptr;
		}

		if (IMovieSceneSectionProviderDecoration* Provider = Cast<IMovieSceneSectionProviderDecoration>(Decoration))
		{
			for (const TObjectPtr<UMovieSceneSection>& Section : Provider->GetSections())
			{
				if (Section)
				{
					return Section;
				}
			}
		}

		// Deliberate fallthrough, including for section-provider decorations that
		// currently host no section. A section-level RootMotionSettingsDecoration
		// implements the provider interface but owns no section of its own - its
		// channels really do live on the outer section's proxy, and
		// test_host_section_for_section_level_settings_is_outer_section asserts
		// exactly that. Returning nullptr here instead breaks it.
		return Decoration->GetTypedOuter<UMovieSceneSection>();
	}
}

TArray<UClass*> UMovieSceneDecorationContainerExtensions::GetCompatibleDecorations(UMovieSceneDecorationContainerObject* Container)
{
	if (!Container)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call GetCompatibleDecorations on a null container"), ELogVerbosity::Error);
		return TArray<UClass*>();
	}

	TSet<UClass*> ClassSet;
	IMovieSceneModule::Get().GetCompatibleDecorationsForContainer(Container, ClassSet);
	return ClassSet.Array();
}

TArray<UObject*> UMovieSceneDecorationContainerExtensions::GetDecorations(UMovieSceneDecorationContainerObject* Container)
{
	if (!Container)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call GetDecorations on a null container"), ELogVerbosity::Error);
		return TArray<UObject*>();
	}

	TArray<UObject*> Result;
	Result.Reserve(Container->GetDecorationEntries().Num());
	Container->ForEachObjectDecoration([&Result](UObject* const InDecoration)
		{
			Result.Add(InDecoration);
		});
	return Result;
}

UObject* UMovieSceneDecorationContainerExtensions::FindDecoration(UMovieSceneDecorationContainerObject* Container, TSubclassOf<UObject> DecorationClass)
{
	if (!Container)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call FindDecoration on a null container"), ELogVerbosity::Error);
		return nullptr;
	}

	if (DecorationClass.Get() == nullptr)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call FindDecoration with a null class"), ELogVerbosity::Error);
		return nullptr;
	}

	return Container->FindDecoration(DecorationClass);
}

UObject* UMovieSceneDecorationContainerExtensions::AddDecoration(UMovieSceneDecorationContainerObject* Container, TSubclassOf<UObject> DecorationClass)
{
	using namespace UE::MovieSceneAnimMixerScripting::Private;

	if (!Container)
	{
		RaiseScriptError(TEXT("Cannot call AddDecoration on a null container"));
		return nullptr;
	}

	if (DecorationClass.Get() == nullptr)
	{
		RaiseScriptError(TEXT("Cannot call AddDecoration with a null class"));
		return nullptr;
	}

	if (UObject* ExistingDecoration = Container->FindDecoration(DecorationClass))
	{
		return ExistingDecoration;
	}

	FScopedTransaction Transaction(LOCTEXT("ScriptAddDecoration", "Add Decoration"));
	Container->Modify();
	// Some decorations add a companion decoration to the owning track when they are added, so the track is recorded too.
	UMovieSceneTrack* OwningTrack = Cast<UMovieSceneTrack>(Container);
	if (!OwningTrack)
	{
		OwningTrack = Container->GetTypedOuter<UMovieSceneTrack>();
	}
	if (OwningTrack)
	{
		OwningTrack->Modify();
	}
	UObject* Decoration = Container->GetOrCreateDecoration(DecorationClass);
	if (!Decoration)
	{
		Transaction.Cancel();
		RaiseScriptError(TEXT("Unable to add the requested decoration"));
		return nullptr;
	}

	// A section-level decoration contributes channels to its host section. The cached proxy is
	// invalidated before Sequencer is told about the new structure.
	if (UMovieSceneSection* HostSection = UE::MovieScene::Private::ResolveDecorationHostSection(Decoration))
	{
		HostSection->InvalidateChannelProxy();
	}

	if (UMovieSceneSequence* OwningSequence = Decoration->GetTypedOuter<UMovieSceneSequence>())
	{
		if (TSharedPtr<ISequencer> SequencerPtr = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer())
		{
			if (SequencerPtr->GetFocusedMovieSceneSequence() == OwningSequence)
			{
				SequencerPtr->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
			}
		}
	}
	return Decoration;
}

void UMovieSceneDecorationContainerExtensions::RemoveDecoration(UMovieSceneDecorationContainerObject* Container, TSubclassOf<UObject> DecorationClass)
{
	if (!Container)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call RemoveDecoration on a null container"), ELogVerbosity::Error);
		return;
	}

	if (DecorationClass.Get() == nullptr)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call RemoveDecoration with a null class"), ELogVerbosity::Error);
		return;
	}

	Container->RemoveDecoration(DecorationClass);
}

TArray<UMovieSceneSection*> UMovieSceneDecorationContainerExtensions::GetDecorationSections(UObject* Decoration)
{
	if (!Decoration)
	{
		FFrame::KismetExecutionMessage(
			TEXT("Cannot call GetDecorationSections on a null decoration"),
			ELogVerbosity::Error);
		return TArray<UMovieSceneSection*>();
	}

	IMovieSceneSectionProviderDecoration* Provider = Cast<IMovieSceneSectionProviderDecoration>(Decoration);
	if (!Provider)
	{
		// Not an error: many decoration types don't host sections, so callers
		// can query uniformly without branching on type.
		return TArray<UMovieSceneSection*>();
	}

	TArray<UMovieSceneSection*> Result;
	for (const TObjectPtr<UMovieSceneSection>& Section : Provider->GetSections())
	{
		if (Section)
		{
			Result.Add(Section);
		}
	}
	return Result;
}

UMovieSceneSection* UMovieSceneDecorationContainerExtensions::CreateAndAddDecorationSection(UObject* Decoration)
{
	if (!Decoration)
	{
		FFrame::KismetExecutionMessage(
			TEXT("Cannot call CreateAndAddDecorationSection on a null decoration"),
			ELogVerbosity::Error);
		return nullptr;
	}

	IMovieSceneSectionProviderDecoration* Provider = Cast<IMovieSceneSectionProviderDecoration>(Decoration);
	if (!Provider)
	{
		// Not an error: many decoration types don't host sections, so a generic
		// caller (e.g. add_decoration) can invoke this without branching on type.
		return nullptr;
	}

	// The transaction has to be open BEFORE the section object is created, not just
	// around the list mutation: object creation is itself transactional state. Opening
	// it afterwards would let undo roll the section list back while leaving the freshly
	// created UMovieSceneSection orphaned, and a redo would re-add a list entry whose
	// creation was never recorded.
	//
	// The mutation needs the same transaction + Modify() treatment as the other mutating
	// entry points in this plugin (SetBoneMatch/ClearBoneMatch/RecenterRootTransform);
	// without it a script-driven add isn't undoable and doesn't dirty the owning package.
	FScopedTransaction Transaction(LOCTEXT("ScriptAddDecorationSection", "Add Decoration Section"));
	Decoration->Modify();

	UMovieSceneSection* NewSection = Provider->CreateNewSection();
	if (!NewSection)
	{
		// Some provider decorations only create sections under specific
		// conditions, so a declined creation is not necessarily an error.
		Transaction.Cancel();
		return nullptr;
	}

	Provider->AddSection(NewSection);

	// AddSection returns void and its base implementation is an empty no-op, so a
	// provider that overrides CreateNewSection but not AddSection silently declines
	// to register. Confirm the section actually landed rather than trusting the call -
	// otherwise this would hand back a section that belongs to nothing and report
	// success.
	//
	// The cancel below is a best-effort unwind, not a rollback: UTransBuffer::Cancel
	// only discards the undo record. Modify() has already dirtied the package, and
	// AddSection ran to completion - all we have established is that the section is
	// absent from GetSections(), not that the provider left everything else alone.
	// Returning nullptr is still the right outcome: an unregistered section is not
	// evaluated by anything, so handing it back would be worse than reporting failure.
	if (!Provider->GetSections().Contains(NewSection))
	{
		FFrame::KismetExecutionMessage(
			TEXT("CreateAndAddDecorationSection: the decoration did not register the new section; returning null rather than an orphaned section"),
			ELogVerbosity::Error);
		Transaction.Cancel();
		return nullptr;
	}

	// The new section contributes channels, so cached proxies and the outliner are stale
	// until they're told. Without this a script-driven add leaves previously-fetched
	// channel proxies and the Sequencer UI showing the pre-add channel set.
	if (UMovieSceneSection* OuterSection = Decoration->GetTypedOuter<UMovieSceneSection>())
	{
		OuterSection->InvalidateChannelProxy();
	}
	NewSection->InvalidateChannelProxy();

	// Only notify a sequencer that is actually editing the sequence we just mutated.
	// The current sequencer may be showing an unrelated Level Sequence, or be drilled
	// into a different subsequence, in which case refreshing it does nothing useful and
	// the mutated sequence still wouldn't be refreshed.
	if (UMovieSceneSequence* OwningSequence = Decoration->GetTypedOuter<UMovieSceneSequence>())
	{
		if (TSharedPtr<ISequencer> SequencerPtr = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer())
		{
			if (SequencerPtr->GetFocusedMovieSceneSequence() == OwningSequence)
			{
				SequencerPtr->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
			}
		}
	}

	return NewSection;
}

UMovieSceneSection* UMovieSceneDecorationContainerExtensions::GetDecorationHostSection(UObject* Decoration)
{
	if (!Decoration)
	{
		FFrame::KismetExecutionMessage(
			TEXT("Cannot call GetDecorationHostSection on a null decoration"),
			ELogVerbosity::Error);
		return nullptr;
	}
	return UE::MovieScene::Private::ResolveDecorationHostSection(Decoration);
}

TArray<UMovieSceneScriptingChannel*> UMovieSceneDecorationContainerExtensions::GetDecorationChannels(UObject* Decoration)
{
	if (!Decoration)
	{
		FFrame::KismetExecutionMessage(
			TEXT("Cannot call GetDecorationChannels on a null decoration"),
			ELogVerbosity::Error);
		return TArray<UMovieSceneScriptingChannel*>();
	}

	UMovieSceneSection* HostSection = UE::MovieScene::Private::ResolveDecorationHostSection(Decoration);
	if (!HostSection)
	{
		FFrame::KismetExecutionMessage(
			TEXT("GetDecorationChannels: could not resolve a host section for this decoration"),
			ELogVerbosity::Error);
		return TArray<UMovieSceneScriptingChannel*>();
	}

	// Decoration channels live on the host section's combined proxy, so the full set comes
	// straight from the shared SequencerScripting path. The AnimMixer-specific
	// FMovieSceneByteChannelDefaultOnly channels are contributed by the custom-channels
	// callback this module registers at startup, so they appear here too.
	return UMovieSceneSectionExtensions::GetAllChannels(HostSection);
}

#undef LOCTEXT_NAMESPACE
