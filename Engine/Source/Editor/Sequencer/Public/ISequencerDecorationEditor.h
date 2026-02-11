// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeatures.h"

class ISequencerSection;
class UMovieSceneSection;
class UMovieSceneTrack;

/**
 * Interface for decoration editors that can create section interfaces for decorations
 * that provide their own sections (via IMovieSceneSectionProviderDecoration).
 *
 * Decorations are generic and can be added to any track type, so the parent track's
 * track editor cannot know how to create section interfaces for decoration-provided sections.
 * Instead, each decoration that provides sections should have a corresponding decoration editor
 * registered via modular features.
 *
 * Example registration in an editor module's StartupModule():
 *
 * class FMyDecorationEditor : public ISequencerDecorationEditor
 * {
 *     virtual UClass* GetDecorationClass() const override { return UMyDecoration::StaticClass(); }
 *     virtual TSharedRef<ISequencerSection> MakeSectionInterface(...) override { return MakeShared<FMySectionInterface>(...); }
 * };
 *
 * IModularFeatures::Get().RegisterModularFeature(ISequencerDecorationEditor::GetModularFeatureName(), MyDecorationEditorPtr);
 */
class ISequencerDecorationEditor : public IModularFeature
{
public:
	virtual ~ISequencerDecorationEditor() = default;

	/**
	 * Get the decoration class this editor handles.
	 * Used to match decorations to their editors.
	 */
	virtual UClass* GetDecorationClass() const = 0;

	/**
	 * Create a section interface for a section provided by this decoration.
	 * The section interface is used for displaying/editing the section in Sequencer.
	 */
	virtual TSharedRef<ISequencerSection> MakeSectionInterface(
		UMovieSceneSection& Section,
		UMovieSceneTrack& OwningTrack,
		FGuid ObjectBinding) = 0;

	/**
	 * Get the modular feature name for decoration editors.
	 */
	static FName GetModularFeatureName()
	{
		static FName Name(TEXT("SequencerDecorationEditor"));
		return Name;
	}

	/**
	 * Find a decoration editor for the given decoration class.
	 * Returns nullptr if none is registered.
	 */
	static ISequencerDecorationEditor* FindDecorationEditor(UClass* DecorationClass)
	{
		if (!DecorationClass)
		{
			return nullptr;
		}

		TArray<ISequencerDecorationEditor*> Editors = IModularFeatures::Get().GetModularFeatureImplementations<ISequencerDecorationEditor>(GetModularFeatureName());
		for (ISequencerDecorationEditor* Editor : Editors)
		{
			if (Editor && Editor->GetDecorationClass() == DecorationClass)
			{
				return Editor;
			}
		}

		return nullptr;
	}
};
