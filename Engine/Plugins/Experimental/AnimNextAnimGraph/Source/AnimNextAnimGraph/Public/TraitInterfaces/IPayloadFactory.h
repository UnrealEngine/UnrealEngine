// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"

class UAnimNextAnimationGraph;
struct FAnimNextDataInterfacePayload;

namespace UE::AnimNext
{

/**
 * IPayloadFactory
 *
 * This interface translates an object and a UAnimNextAnimationGraph into payloads for binding to a graph instance
 */
struct ANIMNEXTANIMGRAPH_API IPayloadFactory : ITraitInterface
{
	DECLARE_ANIM_TRAIT_INTERFACE(IPayloadFactory, 0x766ce644)


	// Gets set of payloads for binding to data interfaces from an object & graph
	// @param	InObject					The object (e.g. AnimSequence). If this is a UAnimNextAnimationGraph, it should be the same object as InGraph
	// @param	InGraph						The graph to be used.
	// @param	InOutGraphPayload			Payload that can be used to communicate with a graph instance
	virtual void GetPayloadFromGraph(FExecutionContext& Context, const TTraitBinding<IPayloadFactory>& Binding, const UObject* InObject, const UAnimNextAnimationGraph* InGraph, FAnimNextDataInterfacePayload& InOutPayload) const;

	// Gets set of payloads for binding to data interfaces from an object & graph
	// Falls back to using user settings if no interface is found in the current stack 
	// @param	InObject					The object (e.g. AnimSequence). If this is a UAnimNextAnimationGraph, it should be the same object as InGraph
	// @param	InGraph						The graph to be used.
	// @param	InOutGraphPayload			Payload that can be used to communicate with a graph instance
	static void GetPayloadForGraphWithFallback(FExecutionContext& Context, const FTraitBinding& Binding, const UObject* InObject, const UAnimNextAnimationGraph* InGraph, FAnimNextDataInterfacePayload& InOutPayload);

#if WITH_EDITOR
	virtual const FText& GetDisplayName() const override;
	virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
};

/**
 * Specialization for trait binding.
 */
template<>
struct TTraitBinding<IPayloadFactory> : FTraitBinding
{
	// @see IPayloadFactory::GetPayloadsFromGraph
	void GetPayloadFromGraph(FExecutionContext& Context, const UObject* InObject, const UAnimNextAnimationGraph* InGraph, FAnimNextDataInterfacePayload& InOutPayload) const
	{
		GetInterface()->GetPayloadFromGraph(Context, *this, InObject, InGraph, InOutPayload);
	}

protected:
	const IPayloadFactory* GetInterface() const { return GetInterfaceTyped<IPayloadFactory>(); }
};
}
