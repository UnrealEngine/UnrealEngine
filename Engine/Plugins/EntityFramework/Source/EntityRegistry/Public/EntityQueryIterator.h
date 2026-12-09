// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityContainerElement.h"

#include "SceneGraph.entity_query_iterator.gen.h"
#include "SceneGraph.null_entity_query_iterator.gen.h"
#include "SceneGraph.slow_entity_array_copy_query_iterator.gen.h"
#include "VerseField.h"
#include "VerseInteropMacros.h"
#include "VerseVM/VVMNativeFunction.h"

#define UE_API ENTITYREGISTRY_API

namespace verse { class entity; }

namespace verse
{

class null_entity_query_iterator : public UObject
{
	NULL_ENTITY_QUERY_ITERATOR_BODY()

public:
	static UE_API null_entity_query_iterator* Instance();

	// entity_query_iterator_interface
	TOptional<TNonNullPtr<verse::entity>> NextValue() { return {}; }
};

class entity_query_iterator : public UObject
{
	ENTITY_QUERY_ITERATOR_BODY()

public:
	// entity_query_iterator_interface
	UE_API TOptional<TNonNullPtr<verse::entity>> NextValue();

private:
	friend FEntityContainerElement;
	
	// TODO: use WeakPtr instead
	const FEntityContainerElement* Source = nullptr;
	FEntityContainerElementWatermark Watermark;

private:
	TOptional<FEntityContainerElementEntities::TConstIterator> MaybeIt;
};

class slow_entity_array_copy_query_iterator : public UObject
{
	SLOW_ENTITY_ARRAY_COPY_QUERY_ITERATOR_BODY()

public:
	// entity_query_iterator_interface
	UE_API TOptional<TNonNullPtr<verse::entity>> NextValue();

	UE_API void Initialize(const TArray<TNonNullPtr<verse::entity>>& InEntities);

private:
	TArray<TNonNullPtr<verse::entity>> Entities;
	int32 CurrentIndex = 0;
};

}

#undef UE_API

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/IsClass_DeprecatedIncludeOrder.h"
#endif
