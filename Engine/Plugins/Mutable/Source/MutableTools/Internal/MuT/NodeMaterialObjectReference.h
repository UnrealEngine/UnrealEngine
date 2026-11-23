// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/PassthroughObject.h"
#include "MuR/Ptr.h"
#include "MuR/Types.h"
#include "MuT/NodeMaterialObject.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeMaterialObjectReference : public NodeMaterialObject
	{
	public:
		PASSTHROUGH_ID ObjectId = PASSTHROUGH_ID_INVALID;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeMaterialObjectReference() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
