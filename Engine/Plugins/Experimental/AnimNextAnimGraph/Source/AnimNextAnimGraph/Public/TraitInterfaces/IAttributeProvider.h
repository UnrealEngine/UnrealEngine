// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"

class UAnimSequenceBase;

namespace UE::AnimNext
{
	/**
	 * Root motion attribute sampling may occur during execution (Ex: Conditionally sampling attributes based on active root motion).
	 * This signature is used to support that deferred execution, each implementing trait is responsible for ensuring callback lifetimes.
	 */
	DECLARE_DELEGATE_RetVal_ThreeParams(FTransform, FOnExtractRootMotionAttribute, float /* StartTime */, float /* DeltaTime */, bool /* bAllowLooping */);

	/**
	 * IAttributeProvider
	 *
	 * This interface provides access to animation attributes such as root motion
	 */
	struct ANIMNEXTANIMGRAPH_API IAttributeProvider : ITraitInterface
	{
		DECLARE_ANIM_TRAIT_INTERFACE(IAttributeProvider, 0x698139d1)

		// Returns a callback that can be used to extract root motion at a later time
		virtual FOnExtractRootMotionAttribute GetOnExtractRootMotionAttribute(FExecutionContext& Context, const TTraitBinding<IAttributeProvider>& Binding) const;

#if WITH_EDITOR
		virtual const FText& GetDisplayName() const override;
		virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
	};

	/**
	 * Specialization for trait binding.
	 */
	template<>
	struct TTraitBinding<IAttributeProvider> : FTraitBinding
	{
		// @see IAttributeProvider::GetOnExtractRootMotionAttribute
		FOnExtractRootMotionAttribute GetOnExtractRootMotionAttribute(FExecutionContext& Context) const
		{
			return GetInterface()->GetOnExtractRootMotionAttribute(Context, *this);
		}

	protected:
		const IAttributeProvider* GetInterface() const { return GetInterfaceTyped<IAttributeProvider>(); }
	};
}
