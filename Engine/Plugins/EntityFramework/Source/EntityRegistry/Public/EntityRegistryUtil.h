// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"

template <typename InterfaceProxyType> struct TInterfaceInstance;
template <typename ObjectType> class TNonNullPtr;

namespace verse { class component; }
namespace verse { class component_query_iterator_interface; }
namespace verse { class entity; }
namespace verse { class entity_query_iterator_interface; }

namespace FEntityRegistryUtil
{
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> ToArray(TInterfaceInstance<verse::entity_query_iterator_interface> InIterator);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::component>> ToArray(TInterfaceInstance<verse::component_query_iterator_interface> InIterator);

	ENTITYREGISTRY_API TSet<TNonNullPtr<verse::entity>> ToSet(TInterfaceInstance<verse::entity_query_iterator_interface> InIterator);
	ENTITYREGISTRY_API TSet<TNonNullPtr<verse::component>> ToSet(TInterfaceInstance<verse::component_query_iterator_interface> InIterator);
}
