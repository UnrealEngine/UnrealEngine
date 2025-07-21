// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

namespace UE::Dataflow
{
	struct IRenderableType;

	/** this registry contains all Dataflow renderable types instances */
	struct FRenderableTypeRegistry
	{
	public:
		using FRenderableTypes = TArray<const IRenderableType*>;

		/** register a renderable type instance - use UE_DATAFLOW_REGISTER_RENDERABLE_TYPE instead of calling this directly for ease of use */
		void Register(const IRenderableType* RenderableType);

		/** Get all the available renderable types for a specific primary type */
		const FRenderableTypes& GetRenderableTypes(FName PrimaryType) const;

		/** get the one and only instance of this registry */
		static FRenderableTypeRegistry& GetInstance();

	private:
		FRenderableTypeRegistry() = default;

	private:
		TMap<FName, FRenderableTypes> RenderableTypesByPrimaryType;
	};
}

// macro to use in a module / plugin to register a specific renderable type class

#define UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(Type) \
	static const Type InstanceOf##Type; \
	FRenderableTypeRegistry::GetInstance().Register(&InstanceOf##Type);
