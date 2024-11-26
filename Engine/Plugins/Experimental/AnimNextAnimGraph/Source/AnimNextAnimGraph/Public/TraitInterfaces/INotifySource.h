// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"

struct FAnimNotifyEventReference;

namespace UE::AnimNext
{
	/**
	 * INotifySource
	 *
	 * This interface exposes a source of animation notify events
	 */
	struct ANIMNEXTANIMGRAPH_API INotifySource : ITraitInterface
	{
		DECLARE_ANIM_TRAIT_INTERFACE(INotifySource, 0x0be015e0)

		// Returns the events of this timeline in the specified time interval
		virtual void GetNotifies(FExecutionContext& Context, const TTraitBinding<INotifySource>& Binding, float StartPosition, float Duration, bool bLooping, TArray<FAnimNotifyEventReference>& OutNotifies) const;

#if WITH_EDITOR
		virtual const FText& GetDisplayName() const override;
		virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
	};

	/**
	 * Specialization for trait binding.
	 */
	template<>
	struct TTraitBinding<INotifySource> : FTraitBinding
	{
		// @see INotifySource::GetNotifies
		void GetNotifies(FExecutionContext& Context, float StartPosition, float Duration, bool bLooping, TArray<FAnimNotifyEventReference>& OutNotifies) const
		{
			return GetInterface()->GetNotifies(Context, *this, StartPosition, Duration, bLooping, OutNotifies);
		}

	protected:
		const INotifySource* GetInterface() const { return GetInterfaceTyped<INotifySource>(); }
	};
}
