// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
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

protected:
	TVal<TOptional<EEntityStreamingPolicy>> EntityStreamingPolicy;
	TVal<TOptional<EChildrenStreamingPolicy>> ChildrenStreamingPolicy;
	TVal<TOptional<double>> StreamingDistance;
};

} // verse