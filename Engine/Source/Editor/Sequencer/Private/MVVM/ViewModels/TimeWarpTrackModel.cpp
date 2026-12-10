// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MVVM/ViewModels/TimeWarpTrackModel.h"

#include "MVVM/ViewModels/EditorSharedViewModelData.h"
#include "Tracks/MovieSceneTimeWarpTrack.h"

namespace UE::Sequencer
{

UE_SEQUENCER_DEFINE_CASTABLE(FTimeWarpTrackModel)
UE_SEQUENCER_DEFINE_VIEW_MODEL_TYPE_ID(FTimeWarpTrackExtension)

FTimeWarpTrackModel::FTimeWarpTrackModel(UMovieSceneTimeWarpTrack* TimeWarpTrack)
	: FTrackModel(TimeWarpTrack)
{}

bool FTimeWarpTrackModel::IsActiveTimeWarp() const
{
	UMovieSceneTimeWarpTrack* Track = Cast<UMovieSceneTimeWarpTrack>(GetTrack());
	return Track && Track->IsTimeWarpActive();
}

void FTimeWarpTrackModel::OnConstruct()
{
	FTrackModel::OnConstruct();

	TViewModelPtr<FEditorSharedViewModelData> Shared = GetSharedData()->CastThisShared<FEditorSharedViewModelData>();
	if (Shared)
	{
		FTimeWarpTrackExtension& TrackExtension = Shared->AddDynamicExtension<FTimeWarpTrackExtension>();
		TrackExtension.WeakTimeWarpModels.Add(SharedThis(this));
	}
}

const FTimeWarpTrackModel* FTimeWarpTrackExtension::GetActiveTimeWarpTrack() const
{
	for (TWeakViewModelPtr<FTimeWarpTrackModel> WeakTimeWarpTrack : WeakTimeWarpModels)
	{
		TViewModelPtr<FTimeWarpTrackModel> TimeWarpTrack = WeakTimeWarpTrack.Pin();
		if (TimeWarpTrack && TimeWarpTrack->IsActiveTimeWarp())
		{
			return TimeWarpTrack.Get();
		}
	}
	return nullptr;
}

} // namespace UE::Sequencer
