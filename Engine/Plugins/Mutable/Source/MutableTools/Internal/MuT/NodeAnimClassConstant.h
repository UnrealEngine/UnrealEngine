// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeAnimClass.h"

#include "MuR/PassthroughObject.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeAnimClassConstant : public NodeAnimClass
	{
	public:
		PASSTHROUGH_ID AnimClassId = PASSTHROUGH_ID_INVALID;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

		virtual ~NodeAnimClassConstant() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
