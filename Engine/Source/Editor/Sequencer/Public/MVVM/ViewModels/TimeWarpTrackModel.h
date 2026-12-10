// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/Extensions/ITimeDomainExtension.h"

class UMovieSceneTimeWarpTrack;

namespace UE::Sequencer
{

struct FTimeWarpTrackModel : FTrackModel, ITimeDomainExtension
{
	UE_SEQUENCER_DECLARE_CASTABLE_API(SEQUENCER_API, FTimeWarpTrackModel, FTrackModel, ITimeDomainExtension)

	SEQUENCER_API FTimeWarpTrackModel(UMovieSceneTimeWarpTrack* TimeWarpTrack);

	bool ShouldAnchorToTop() const override
	{
		return true;
	}

	SEQUENCER_API bool IsActiveTimeWarp() const;

	ETimeDomain GetDomain() const override
	{
		return ETimeDomain::Unwarped;
	}

	void OnConstruct() override;
};

class FTimeWarpTrackExtension : public IDynamicExtension
{
public:

	UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID_API(SEQUENCER_API, FTimeWarpTrackExtension)

	SEQUENCER_API const FTimeWarpTrackModel* GetActiveTimeWarpTrack() const;

	TArray<TWeakViewModelPtr<FTimeWarpTrackModel>> WeakTimeWarpModels;
};

} // namespace UE::Sequencer
