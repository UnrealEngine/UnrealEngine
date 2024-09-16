// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraitInterfaces/IBlendStack.h"

#include "TraitCore/ExecutionContext.h"

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT_INTERFACE(IBlendStack)

#if WITH_EDITOR
	const FText& IBlendStack::GetDisplayName() const
	{
		static FText InterfaceName = NSLOCTEXT("TraitInterfaces", "TraitInterface_IBlendStack_Name", "Sub Graph");
		return InterfaceName;
	}
	const FText& IBlendStack::GetDisplayShortName() const
	{
		static FText InterfaceShortName = NSLOCTEXT("TraitInterfaces", "TraitInterface_IBlendStack_ShortName", "SBG");
		return InterfaceShortName;
	}
#endif // WITH_EDITOR

	void IBlendStack::PushGraph(FExecutionContext& Context, const TTraitBinding<IBlendStack>& Binding, IBlendStack::FGraphRequest&& GraphRequest) const
	{
		TTraitBinding<IBlendStack> SuperBinding;
		if (Binding.GetStackInterfaceSuper(SuperBinding))
		{
			SuperBinding.PushGraph(Context, MoveTemp(GraphRequest));
		}
	}

	void IBlendStack::GetActiveGraph(FExecutionContext& Context, const TTraitBinding<IBlendStack>& Binding, IBlendStack::FGraphRequestPtr& OutGraphRequest) const
	{
		TTraitBinding<IBlendStack> SuperBinding;
		if (Binding.GetStackInterfaceSuper(SuperBinding))
		{
			SuperBinding.GetActiveGraph(Context, OutGraphRequest);
			return;
		}

		OutGraphRequest = nullptr;
	}
}
