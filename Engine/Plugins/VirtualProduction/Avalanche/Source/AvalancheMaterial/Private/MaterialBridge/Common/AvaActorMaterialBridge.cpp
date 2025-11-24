// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Common/AvaActorMaterialBridge.h"
#include "GameFramework/Actor.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava::Private
{
// Iterates the components of an actor and calls the given func for every valid component with a found material bridge
EControlFlow ForEachBridgedComponent(const AActor& InActor, TNotNull<const FMaterialBridgeRegistry*> InRegistry, TFunctionRef<EControlFlow(TNotNull<UActorComponent*>, TNotNull<const FMaterialBridge*>)> InFunc)
{
	EControlFlow ControlFlow = EControlFlow::Continue;

	constexpr bool bIncludeFromChildActors = true;

	InActor.ForEachComponent(bIncludeFromChildActors,
		[&ControlFlow, &InFunc, &InRegistry](UActorComponent* InComponent)
		{
			if (!InComponent || ControlFlow != EControlFlow::Continue)
			{
				return;
			}
			if (const FMaterialBridge* MaterialBridge = InRegistry->GetMaterialBridge(FConstDataView(InComponent)))
			{
				ControlFlow = InFunc(InComponent, MaterialBridge);
			}
		});

	return ControlFlow;
}

} // UE::Ava::Private

namespace UE::Ava
{

const UStruct* FActorMaterialBridge::OnGetBridgedType() const
{
	return AActor::StaticClass();
}

EControlFlow FActorMaterialBridge::OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	const AActor& Actor = InContext.MaterialContainer.Get<const AActor>();

	return Private::ForEachBridgedComponent(Actor, InOptions.MaterialBridgeRegistry,
		[&InContext, &InFunc, &InOptions](TNotNull<UActorComponent*> InComponent, TNotNull<const FMaterialBridge*> InMaterialBridge)->EControlFlow
		{
			return InMaterialBridge->AccessSlots(FReadSlotContext(InComponent, &InContext), InFunc, InOptions);
		});

}

} // UE::Ava
