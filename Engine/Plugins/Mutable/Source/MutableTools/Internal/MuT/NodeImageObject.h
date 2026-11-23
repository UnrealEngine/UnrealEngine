// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/Node.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	/** Engine texture. Not an image: use it where an image is expected through NodeImageToMutable or NodeImageConvert. */
	class NodeImageObject : public Node
	{
	public:
		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }
	
	protected:
		virtual ~NodeImageObject() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API

