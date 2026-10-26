// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Parameters.h"
#include "MuR/Ptr.h"
#include "MuT/Node.h"
#include "MuT/NodeExternal.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	class NodeExternalParameter : public NodeExternal
	{
	public:
		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		virtual ~NodeExternalParameter() override = default;

	private:
		static UE_API FNodeType StaticType;

	public:
		TManagedPtr<const FInstancedStruct> DefaultValue;
		
		FString Name;
		FString UID;

	};
}


#undef UE_API
