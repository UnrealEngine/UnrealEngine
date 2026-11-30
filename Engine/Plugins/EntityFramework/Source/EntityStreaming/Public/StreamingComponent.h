// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "StreamingFilter.h"
#include "SceneGraph.streaming_component.gen.h"
#include "SceneGraph.entity_streaming_policy.gen.h"
#include "SceneGraph.children_streaming_policy.gen.h"

using EEntityStreamingPolicy = Eentity_streaming_policy;
using EChildrenStreamingPolicy = Echildren_streaming_policy;

namespace verse
{

class streaming_component : public component
{
	STREAMING_COMPONENT_DEF();

public:
	inline TOptional<EEntityStreamingPolicy> GetStreamingEntityPolicy() const
	{
		return EntityStreamingPolicy.Get();
	}

	inline TOptional<EChildrenStreamingPolicy> GetStreamingChildrenPolicy() const
	{
		return ChildrenStreamingPolicy.Get();
	}

	inline TOptional<double> GetStreamingDistance() const
	{
		return StreamingDistance.Get();
	}

	/** The classes of the streaming filters the entity lists. See EntityStreamingFilters.h. */
	inline TArray<UClass*> GetFilters() const
	{
		TArray<UClass*> FilterClasses;
		for (const verse::concrete_subtype<verse::streaming_filter>& FilterClass : Filters.Get())
		{
			// An entry can be empty: one just added in the editor, or one whose class is gone.
			if (UClass* Class = FilterClass.AsUEClassNullableUnsafeDoNotUse())
			{
				FilterClasses.Add(Class);
			}
		}
		return FilterClasses;
	}

	/** The number of entries of the list of filters, the empty ones included. */
	inline int32 GetNumFilterEntries() const
	{
		return Filters.Get().Num();
	}

protected:
	TVal<TOptional<EEntityStreamingPolicy>> EntityStreamingPolicy;
	TVal<TOptional<EChildrenStreamingPolicy>> ChildrenStreamingPolicy;
	TVal<TOptional<double>> StreamingDistance;
	TVal<TArray<verse::concrete_subtype<verse::streaming_filter>>> Filters;
};

} // verse