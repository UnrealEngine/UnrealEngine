// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeAnimClass.h"

#include "MuR/Ptr.h"
#include "MuT/NodeRange.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeAnimClassParameter : public NodeAnimClass
	{
	public:
		FString Name;

		FString UID;

		TArray<Ptr<NodeRange>> Ranges;

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

		virtual ~NodeAnimClassParameter() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
