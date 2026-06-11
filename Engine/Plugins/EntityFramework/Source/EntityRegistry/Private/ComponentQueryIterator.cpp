// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentQueryIterator.h"
#include "SceneGraph.null_component_query_iterator.gen.ipp"
#include "SceneGraph.slow_component_array_copy_query_iterator.gen.ipp"

verse::null_component_query_iterator* verse::null_component_query_iterator::Instance()
{
	return verse::null_component_query_iterator::StaticClass()->GetDefaultObject<verse::null_component_query_iterator>();
}

TOptional<TNonNullPtr<verse::component>> verse::slow_component_array_copy_query_iterator::NextValue()
{
	if (CurrentIndex < Components.Num())
	{
		return { Components[CurrentIndex++] };
	}

	return {};
}

void verse::slow_component_array_copy_query_iterator::Initialize(const TArray<TNonNullPtr<verse::component>>& InComponents)
{
	Components = InComponents;
	CurrentIndex = 0;
}
