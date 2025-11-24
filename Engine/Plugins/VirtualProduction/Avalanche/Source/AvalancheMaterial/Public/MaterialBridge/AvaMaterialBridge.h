// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaEnums.h"
#include "AvaMaterialBridgeSlot.h"
#include "Containers/ContainersFwd.h"
#include "Context/AvaMaterialBridgeReadSlotContext.h"
#include "StructUtils/StructUtilsTypes.h"
#include "UObject/ObjectPtr.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

namespace UE::Ava
{

/** 
 * Base class that allows interacting with material containers from any type of data view (Actors, ActorComponents, etc). 
 * A Material Bridge allows the user to generically access a material container's material slots for read (see AccessSlots)
 */
class FMaterialBridge
{
public:
	using FSlot              = FMaterialBridgeSlot;
	using FReadSlotOptions   = FMaterialBridgeReadSlotOptions;
	using FReadSlotContext   = FMaterialBridgeReadSlotContext;

	virtual ~FMaterialBridge() = default;

	/** Initializes the bridge for use */
	void Initialize(uint32 InPriority);

	/** Retrieves the type that this bridge supports */
	UE_API const UStruct* GetBridgedType() const;

	/** Get the priority of this bridge in relation to other bridges of the same bridged type */
	uint32 GetPriority() const;

	/**
	 * Whether this Material Bridge supports the given Material Container.
	 * @param InMaterialContainer a valid material container of the supported type of this material bridge.
	 * @return true if this material bridge supports the container, false otherwise.
	 */
	UE_API bool IsMaterialContainerSupported(FConstDataView InMaterialContainer) const;

	/**
	 * Access the found material slots in the given context for read.
	 * @param InContext the current context to access materials
	 * @param InFunc function to call for each material slot accessed.
	 * @param InOptions access options. see FMaterialBridgeReadSlotAccessOptions
	 * @return the iteration result of AccessSlots.
	 */
	UE_API EControlFlow AccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const;

protected:
	/** Retrieves the type that this bridge supports. Only called once in Initialize() */
	virtual const UStruct* OnGetBridgedType() const = 0;

	/**  Whether this material bridge supports the given material container.*/
	virtual bool OnIsMaterialContainerSupported(FConstDataView InMaterialContainer) const
	{
		return true;
	}

	/** Accesses the found material slots in the given context for read */
	virtual EControlFlow OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
	{
		return EControlFlow::Continue;
	}

private:
	/** The type that this Material Bridge works on */
	TObjectPtr<const UStruct> BridgedType;

	/** The priority of this bridge in relation to other bridges of the same bridged type */
	uint32 Priority = 0;
};

} // UE::Ava

#undef UE_API
