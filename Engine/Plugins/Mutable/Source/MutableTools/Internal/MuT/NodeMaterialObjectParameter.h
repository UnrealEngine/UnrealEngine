// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeMaterialObject.h"

#include "MuR/Ptr.h"
#include "MuT/NodeRange.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeMaterialObjectParameter : public NodeMaterialObject
	{
	public:
		/** Name of the parameter */
		FString Name;

		/** User provided ID to identify the parameter. */
		FString UID;

		/** Ranges for the parameter in case it is multidimensional. */
		TArray<Ptr<NodeRange>> Ranges;

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeMaterialObjectParameter() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
