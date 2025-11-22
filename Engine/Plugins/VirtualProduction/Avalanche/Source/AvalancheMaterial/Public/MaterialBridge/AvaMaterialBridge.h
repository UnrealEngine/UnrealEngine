// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMaterialBridgeVisitContext.h"
#include "Containers/ContainersFwd.h"
#include "StructUtils/StructUtilsTypes.h"
#include "UObject/ObjectPtr.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

namespace UE::Ava
{

/** Base class that allows interacting with materials from any type of data view (Actors, ActorComponents, etc). */
class FMaterialBridge
{
public:
	using EVisitFlow = EMaterialBridgeVisitFlow;
	using FVisitOptions = FMaterialBridgeVisitOptions;
	using FVisitContext = FMaterialBridgeVisitContext;

	virtual ~FMaterialBridge() = default;

	/** Initializes the bridge for use */
	void Initialize(uint32 InPriority);

	/** Retrieves the type that this bridge supports */
	UE_API const UStruct* GetBridgedType() const;

	/** Get the priority of this bridge in relation to other bridges of the same bridged type */
	uint32 GetPriority() const;

	/**
	 * Whether this Material Bridge supports the given Material Container.
	 * @param InContainer a valid material container of the supported type of this material bridge.
	 * @return true if this material bridge supports the container, false otherwise.
	 */
	UE_API bool Supports(FConstDataView InContainer) const;

	/**
	 * Visits all the used materials in the given context.
	 * @param InContext the current context to find materials from.
	 * @param InFunc function to call for each material found.
	 * @param InOptions visit options. see FVisitOptions
	 * @return the iteration result of VisitMaterials.
	 */
	UE_API EVisitFlow VisitMaterials(const FVisitContext& InContext, TFunctionRef<EVisitFlow(const FVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions = {}) const;

protected:
	/** Retrieves the type that this bridge supports. Only called once in Initialize() */
	virtual const UStruct* OnGetBridgedType() const = 0;

	/**  Whether this material bridge supports the given material container.*/
	virtual bool OnSupports(FConstDataView InContainer) const
	{
		return true;
	}

	/** Get all the used materials in the given context. */
	virtual EVisitFlow OnVisitMaterials(const FVisitContext& InContext, TFunctionRef<EVisitFlow(const FVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const = 0;

private:
	/** The type that this Material Bridge works on */
	TObjectPtr<const UStruct> BridgedType;

	/** The priority of this bridge in relation to other bridges of the same bridged type */
	uint32 Priority = 0;
};

} // UE::Ava

#undef UE_API
