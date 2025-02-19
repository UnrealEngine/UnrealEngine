// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"

namespace UE::AnimNext
{
	/**
	 * ITimelinePlayer
	 *
	 * This interface exposes timeline playing behavior.
	 */
	struct ANIMNEXTANIMGRAPH_API ITimelinePlayer : ITraitInterface
	{
		DECLARE_ANIM_TRAIT_INTERFACE(ITimelinePlayer, 0xce8c6566)

		// Advances time by the provided delta time (positive or negative) on this timeline player
		virtual void AdvanceBy(FExecutionContext& Context, const TTraitBinding<ITimelinePlayer>& Binding, float DeltaTime) const;

#if WITH_EDITOR
		virtual const FText& GetDisplayName() const override;
		virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
	};

	/**
	 * Specialization for trait binding.
	 */
	template<>
	struct TTraitBinding<ITimelinePlayer> : FTraitBinding
	{
		// @see ITimelinePlayer::AdvanceBy
		void AdvanceBy(FExecutionContext& Context, float DeltaTime) const
		{
			GetInterface()->AdvanceBy(Context, *this, DeltaTime);
		}

	protected:
		const ITimelinePlayer* GetInterface() const { return GetInterfaceTyped<ITimelinePlayer>(); }
	};
}
