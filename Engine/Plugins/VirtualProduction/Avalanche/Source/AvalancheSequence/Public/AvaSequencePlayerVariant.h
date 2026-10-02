// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Misc/TVariant.h"

class IMovieScenePlayer;

template<typename... InPlayerTypes>
struct TAvaSequencePlayerVariant
{
	template<UE::CDerivedFrom<IMovieScenePlayer> InPlayerType>
	TAvaSequencePlayerVariant(InPlayerType* InPlayer)
		: PlayerVariant(TInPlaceType<InPlayerType*>(), InPlayer)
	{
	}

	IMovieScenePlayer* Get() const
	{
		return ::Visit(*this, PlayerVariant);
	}

	template<typename InPlayerType>
	IMovieScenePlayer* operator()(InPlayerType* InPlayer) const
	{
		return InPlayer;
	}

	template<typename InPlayerType>
	InPlayerType* TryGet() const
	{
		if (InPlayerType* const * Player = PlayerVariant.template TryGet<InPlayerType*>())
		{
			return *Player;
		}
		return nullptr;
	}

private:
	TVariant<InPlayerTypes*...> PlayerVariant;
};
