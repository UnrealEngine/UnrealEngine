// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuR/ImageTypes.h"
#include "MuT/Node.h"
#include "MuT/NodeImageParameter.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeImageParameterConvert : public NodeImage
	{
	public:
		Ptr<NodeImageParameter> ImageParameter;
		FImageDesc ImageDescriptor;
		
		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		virtual ~NodeImageParameterConvert() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
