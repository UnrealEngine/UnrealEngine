// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeAnimClass.h"

#include "MuR/Ptr.h"
#include "Containers/Map.h"


namespace UE::Mutable::Private
{
	/** Links a set of Added Anim Classes onto a Base Anim Class, each under a tag. The map is expanded
	 *  into a chain of AC_LINK ops at code-generation time. */
	class NodeAnimClassLink : public NodeAnimClass
	{
	public:

		/** Base Anim Class the others are linked onto. */
		Ptr<NodeAnimClass> Base;

		/** Map of tag (FName) -> Anim Class to link under that tag. */
		TMap<FName, Ptr<NodeAnimClass>> LinkedAnimClasses;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

		virtual ~NodeAnimClassLink() override {}

	private:
		static MUTABLETOOLS_API FNodeType StaticType;
	};
}
