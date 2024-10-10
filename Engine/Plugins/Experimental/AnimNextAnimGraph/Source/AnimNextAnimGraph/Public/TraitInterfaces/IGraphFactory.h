// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/StructView.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"

class UAnimNextAnimationGraph;

namespace UE::AnimNext
{
	/**
	 * IGraphFactory
	 *
	 * This interface translates an object and payload struct into a UAnimNextAnimationGraph and payload instance(s), ready for instantiation
	 */
	struct ANIMNEXTANIMGRAPH_API IGraphFactory : ITraitInterface
	{
		DECLARE_ANIM_TRAIT_INTERFACE(IGraphFactory, 0xb5c08dd6)

		// Gets a graph and a set of native interfaces from an object
		// @param	InObject				The object to manufacture a graph for (e.g. AnimSequence). If this is a UAnimNextAnimationGraph, it should be returned verbatim
		// @return The graph to be used.
		virtual const UAnimNextAnimationGraph* GetGraphFromObject(FExecutionContext& Context, const TTraitBinding<IGraphFactory>& Binding, const UObject* InObject) const;

		// Gets a graph and a set of native interfaces from an object
		// Falls back to using user settings if no interface is found in the current stack, or if an interface was found but returns nullptr
		// @param	InObject				The object to manufacture a graph for (e.g. AnimSequence). If this is a UAnimNextAnimationGraph, it should be returned verbatim
		// @return The graph to be used.
		static const UAnimNextAnimationGraph* GetGraphFromObjectWithFallback(FExecutionContext& Context, const FTraitBinding& InBinding, const UObject* InObject);

#if WITH_EDITOR
		virtual const FText& GetDisplayName() const override;
		virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
	};

	/**
	 * Specialization for trait binding.
	 */
	template<>
	struct TTraitBinding<IGraphFactory> : FTraitBinding
	{
		// @see IGraphFactory::GetGraphFromObject
		const UAnimNextAnimationGraph* GetGraphFromObject(FExecutionContext& Context, const UObject* InObject) const
		{
			return GetInterface()->GetGraphFromObject(Context, *this, InObject);
		}

	protected:
		const IGraphFactory* GetInterface() const { return GetInterfaceTyped<IGraphFactory>(); }
	};
}
