// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"
#include "AlphaBlend.h"
#include "AnimNextDataInterfacePayload.h"
#include "IPayloadFactory.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextGraphInstancePtr.h"

namespace UE::AnimNext
{
	/**
	 * IBlendStack
	 *
	 * This interface exposes anything needed to push a new subgraph
	 */
	struct ANIMNEXTANIMGRAPH_API IBlendStack : ITraitInterface
	{
		DECLARE_ANIM_TRAIT_INTERFACE(IBlendStack, 0xf3468e64)

		struct FGraphRequest
		{
			/**
			 * TODO: Add more blend options here as we need them.
			 * Consider making dynamic payload if we want to implement a special blend framework.
			 */

			// Payload applied to the AnimationGraph's variables via its data interfaces.
			FAnimNextDataInterfacePayload GraphPayload;

			// Blend-in duration for this graph request 
			FAlphaBlendArgs BlendArgs;

			// The template graph to use for the new graph instance
			TObjectPtr<const UAnimNextAnimationGraph> AnimationGraph;

			// The object that was used for factory generation of the graph.
			// Used as a key to allow identification of this request without inspecting payloads.
			TObjectPtr<const UObject> FactoryObject;
		};

		typedef FGraphRequest* FGraphRequestPtr;

		// Pushes a new subgraph along with blend settings defined in GraphRequest. Outputs the in-place created subgraph OutGraphInstance
		virtual void PushGraph(FExecutionContext& Context, const TTraitBinding<IBlendStack>& Binding, IBlendStack::FGraphRequest&& GraphRequest) const;
		
		// Gets the graph request info from the most recent PushGraph
		virtual void GetActiveGraph(FExecutionContext& Context, const TTraitBinding<IBlendStack>& Binding, IBlendStack::FGraphRequestPtr& OutGraphRequest) const;

#if WITH_EDITOR
		virtual const FText& GetDisplayName() const override;
		virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
	};

	/**
	 * Specialization for trait binding.
	 */
	template<>
	struct TTraitBinding<IBlendStack> : FTraitBinding
	{
		// @see IBlendStack::PushGraph
		void PushGraph(FExecutionContext& Context, IBlendStack::FGraphRequest&& GraphRequest) const
		{
			GetInterface()->PushGraph(Context, *this, MoveTemp(GraphRequest));
		}

		// @see IBlendStack::GetActiveGraph
		void GetActiveGraph(FExecutionContext& Context, IBlendStack::FGraphRequestPtr& OutGraphRequest) const
		{
			GetInterface()->GetActiveGraph(Context, *this, OutGraphRequest);
		}
		
	protected:
		const IBlendStack* GetInterface() const { return GetInterfaceTyped<IBlendStack>(); }
	};
}
