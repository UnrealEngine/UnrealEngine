// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneGraph.null_component_query_iterator.gen.h"
#include "SceneGraph.slow_component_array_copy_query_iterator.gen.h"
#include "Templates/IsClass.h"
#include "VerseField.h"
#include "VerseInteropMacros.h"
#include "VerseVM/VVMNativeFunction.h"

#define UE_API ENTITYREGISTRY_API

namespace verse { class component; }

namespace verse
{

class null_component_query_iterator : public UObject
{
	NULL_COMPONENT_QUERY_ITERATOR_BODY()

public:
	static UE_API null_component_query_iterator* Instance();

	// component_query_iterator_interface
	TOptional<TNonNullPtr<verse::component>> NextValue() { return {}; }
};

class slow_component_array_copy_query_iterator : public UObject
{
	SLOW_COMPONENT_ARRAY_COPY_QUERY_ITERATOR_BODY()

public:
	// component_query_iterator_interface
	UE_API TOptional<TNonNullPtr<verse::component>> NextValue();

	UE_API void Initialize(const TArray<TNonNullPtr<verse::component>>& InEntities);

private:
	TArray<TNonNullPtr<verse::component>> Components;
	int32 CurrentIndex = 0;
};

}

#undef UE_API
