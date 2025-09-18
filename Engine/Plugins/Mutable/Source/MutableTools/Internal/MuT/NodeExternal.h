// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/Node.h"
#include "StructUtils/InstancedStruct.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeExternal : public Node
	{
	public:
		// Node interface
		virtual const FNodeType* GetType() const override { return GetStaticType(); }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeExternal() override {}

	private:
		static UE_API FNodeType StaticType;

	public:
		FInstancedStruct OperationInstancedStruct;

		TArray<Ptr<Node>> Inputs;
	};
}


#undef UE_API
