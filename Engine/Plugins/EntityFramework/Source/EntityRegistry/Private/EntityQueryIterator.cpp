// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityQueryIterator.h"
#include "SceneGraph.entity_query_iterator.gen.ipp"
#include "SceneGraph.null_entity_query_iterator.gen.ipp"
#include "SceneGraph.slow_entity_array_copy_query_iterator.gen.ipp"

verse::null_entity_query_iterator* verse::null_entity_query_iterator::Instance()
{
	return verse::null_entity_query_iterator::StaticClass()->GetDefaultObject<verse::null_entity_query_iterator>();
}

TOptional<TNonNullPtr<verse::entity>> verse::entity_query_iterator::NextValue()
{
	if (Source == nullptr)
	{
		return {};
	}

	if (Source->IsIteratorValid(*this) == false)
	{
		return {};
	}

	if (MaybeIt.IsSet())
	{
		FEntityContainerElementEntities::TConstIterator& It = MaybeIt.GetValue();
		if (!It)
		{
			MaybeIt.Reset();
			Source = nullptr;
			return {};
		}
		TNonNullPtr<verse::entity> ReturnValue = It.Key();
		++It;
		return { ReturnValue };
	}
	else if (Source != nullptr)
	{
		MaybeIt = Source->CreateIterator();
		return NextValue();
	}

	return {};
}

TOptional<TNonNullPtr<verse::entity>> verse::slow_entity_array_copy_query_iterator::NextValue()
{
	if (CurrentIndex < Entities.Num())
	{
		return { Entities[CurrentIndex++] };
	}

	return {};
}

void verse::slow_entity_array_copy_query_iterator::Initialize(const TArray<TNonNullPtr<verse::entity>>& InEntities)
{
	Entities = InEntities;
	CurrentIndex = 0;
}
