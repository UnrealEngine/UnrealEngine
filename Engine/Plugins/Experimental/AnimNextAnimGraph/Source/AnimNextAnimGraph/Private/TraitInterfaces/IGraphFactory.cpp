// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraitInterfaces/IGraphFactory.h"

#include "AnimNextAnimGraphSettings.h"
#include "TraitCore/ExecutionContext.h"

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT_INTERFACE(IGraphFactory)

#if WITH_EDITOR
	const FText& IGraphFactory::GetDisplayName() const
	{
		static FText InterfaceName = NSLOCTEXT("TraitInterfaces", "TraitInterface_IGraphFactory_Name", "Graph Factory");
		return InterfaceName;
	}
	const FText& IGraphFactory::GetDisplayShortName() const
	{
		static FText InterfaceShortName = NSLOCTEXT("TraitInterfaces", "TraitInterface_IGraphFactory_ShortName", "GF");
		return InterfaceShortName;
	}
#endif // WITH_EDITOR

	const UAnimNextAnimationGraph* IGraphFactory::GetGraphFromObject(FExecutionContext& Context, const TTraitBinding<IGraphFactory>& Binding, const UObject* InObject) const
	{
		TTraitBinding<IGraphFactory> SuperBinding;
		if (Binding.GetStackInterfaceSuper(SuperBinding))
		{
			return SuperBinding.GetGraphFromObject(Context, InObject);
		}
		return nullptr;
	}

	const UAnimNextAnimationGraph* IGraphFactory::GetGraphFromObjectWithFallback(FExecutionContext& Context, const FTraitBinding& InBinding, const UObject* InObject)
	{
		TTraitBinding<IGraphFactory> GraphFactoryBinding;
		if(InBinding.GetStackInterface<IGraphFactory>(GraphFactoryBinding))
		{
			const UAnimNextAnimationGraph* AnimationGraph = GraphFactoryBinding.GetGraphFromObject(Context, InObject);
			if(AnimationGraph != nullptr)
			{
				return AnimationGraph;
			}
		}

		return GetDefault<UAnimNextAnimGraphSettings>()->GetGraphFromObject(InObject);
	}

}
