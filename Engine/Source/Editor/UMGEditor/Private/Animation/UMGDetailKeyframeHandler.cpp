// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/UMGDetailKeyframeHandler.h"
#include "Animation/WidgetAnimation.h"

#include "PropertyHandle.h"
#include "MovieScene.h"

FUMGDetailKeyframeHandler::FUMGDetailKeyframeHandler(TSharedPtr<FWidgetBlueprintEditor> InBlueprintEditor)
	: BlueprintEditor( InBlueprintEditor )
{}

bool FUMGDetailKeyframeHandler::IsPropertyKeyable(const UClass* InObjectClass, const IPropertyHandle& InPropertyHandle) const
{
	TSharedPtr<FWidgetBlueprintEditor> PinnedEditor = BlueprintEditor.Pin();
	if (!PinnedEditor.IsValid())
	{
		return false;
	}

	TSharedPtr<ISequencer> Sequencer = PinnedEditor->GetSequencer();
	return Sequencer.IsValid() && Sequencer->CanKeyProperty(FCanKeyPropertyParams(InObjectClass, InPropertyHandle));
}

bool FUMGDetailKeyframeHandler::IsPropertyKeyingEnabled() const
{
	TSharedPtr<FWidgetBlueprintEditor> PinnedEditor = BlueprintEditor.Pin();
	if (!PinnedEditor.IsValid())
	{
		return false;
	}

	TSharedPtr<ISequencer> Sequencer = PinnedEditor->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return false;
	}

	UMovieSceneSequence* Sequence = Sequencer->GetRootMovieSceneSequence();
	return Sequence != nullptr && Sequence != UWidgetAnimation::GetNullAnimation();
}

bool FUMGDetailKeyframeHandler::IsPropertyAnimated(const IPropertyHandle& PropertyHandle, UObject *ParentObject) const
{
	TSharedPtr<FWidgetBlueprintEditor> PinnedEditor = BlueprintEditor.Pin();
	TSharedPtr<ISequencer> Sequencer = PinnedEditor.IsValid() ? PinnedEditor->GetSequencer() : TSharedPtr<ISequencer>();
	if (Sequencer.IsValid() && Sequencer->GetFocusedMovieSceneSequence())
	{
		constexpr bool bCreateHandleIfMissing = false;
		FGuid ObjectHandle = Sequencer->GetHandleToObject(ParentObject, bCreateHandleIfMissing);
		if (ObjectHandle.IsValid()) 
		{
			UMovieScene* MovieScene = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene();
			FProperty* Property = PropertyHandle.GetProperty();
			TSharedRef<FPropertyPath> PropertyPath = FPropertyPath::CreateEmpty();
			PropertyPath->AddProperty(FPropertyInfo(Property));
			FName PropertyName(*PropertyPath->ToString(TEXT(".")));
			TSubclassOf<UMovieSceneTrack> TrackClass; //use empty @todo find way to get the UMovieSceneTrack from the Property type.
			return MovieScene->FindTrack(TrackClass, ObjectHandle, PropertyName) != nullptr;
		}
	}
	return false;
}

EPropertyKeyedStatus FUMGDetailKeyframeHandler::GetPropertyKeyedStatus(const IPropertyHandle& PropertyHandle) const
{
	TSharedPtr<FWidgetBlueprintEditor> PinnedEditor = BlueprintEditor.Pin();
	TSharedPtr<ISequencer> Sequencer = PinnedEditor.IsValid() ? PinnedEditor->GetSequencer() : TSharedPtr<ISequencer>();
	if (Sequencer.IsValid())
	{
		return Sequencer->GetPropertyKeyedStatus(PropertyHandle);
	}
	return EPropertyKeyedStatus::NotKeyed;
}

void FUMGDetailKeyframeHandler::OnKeyPropertyClicked(const IPropertyHandle& KeyedPropertyHandle)
{
	TArray<UObject*> Objects;
	KeyedPropertyHandle.GetOuterObjects( Objects );

	FKeyPropertyParams KeyPropertyParams(Objects, KeyedPropertyHandle, ESequencerKeyMode::ManualKeyForced);

	TSharedPtr<FWidgetBlueprintEditor> PinnedEditor = BlueprintEditor.Pin();
	if (!PinnedEditor.IsValid())
	{
		return;
	}

	if (TSharedPtr<ISequencer> Sequencer = PinnedEditor->GetSequencer())
	{
		Sequencer->KeyProperty(KeyPropertyParams);
	}
}
