// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraitInterfaces/IPayloadFactory.h"

#include "AnimNextAnimGraphSettings.h"
#include "TraitCore/ExecutionContext.h"

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT_INTERFACE(IPayloadFactory)

#if WITH_EDITOR
	const FText& IPayloadFactory::GetDisplayName() const
	{
		static FText InterfaceName = NSLOCTEXT("TraitInterfaces", "TraitInterface_IPayloadFactory_Name", "Payload Factory");
		return InterfaceName;
	}
	const FText& IPayloadFactory::GetDisplayShortName() const
	{
		static FText InterfaceShortName = NSLOCTEXT("TraitInterfaces", "TraitInterface_IPayloadFactory_ShortName", "PF");
		return InterfaceShortName;
	}
#endif // WITH_EDITOR

	void IPayloadFactory::GetPayloadFromGraph(FExecutionContext& Context, const TTraitBinding<IPayloadFactory>& Binding, const UObject* InObject, const UAnimNextAnimationGraph* InGraph, FAnimNextDataInterfacePayload& InOutPayload) const
	{
		TTraitBinding<IPayloadFactory> SuperBinding;
		if (Binding.GetStackInterfaceSuper(SuperBinding))
		{
			SuperBinding.GetPayloadFromGraph(Context, InObject, InGraph, InOutPayload);
		}
	}

	void IPayloadFactory::GetPayloadForGraphWithFallback(FExecutionContext& Context, const FTraitBinding& InBinding, const UObject* InObject, const UAnimNextAnimationGraph* InGraph, FAnimNextDataInterfacePayload& InOutPayload)
	{
		TTraitBinding<IPayloadFactory> PayloadFactoryBinding;
		if(InBinding.GetStackInterface<IPayloadFactory>(PayloadFactoryBinding))
		{
			PayloadFactoryBinding.GetPayloadFromGraph(Context, InObject, InGraph, InOutPayload);
		}
		else
		{
			GetDefault<UAnimNextAnimGraphSettings>()->GetNativePayloadFromGraph(InObject, InGraph, InOutPayload);
		}
	}
}
