// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityRegistryUtil.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "InterfaceInstance.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMIfNoRuntimeError.h"
#include "Entity.h"
#include "Component.h"

#include "SceneGraph.component_query_iterator_interface.gen.h"
#include "SceneGraph.component_query_iterator_interface.gen.ipp"
#include "SceneGraph.entity_query_iterator_interface.gen.h"
#include "SceneGraph.entity_query_iterator_interface.gen.ipp"

template<class IteratorInterfaceType, class ElementType>
TArray<TNonNullPtr<ElementType>> InternalToArray(TInterfaceInstance<IteratorInterfaceType> InIterator)
{
	TArray<TNonNullPtr<ElementType>> OutElements;
	while (true)
	{
		TOptional<TNonNullPtr<ElementType>> MaybeElement = FDecidesContext::Transact([&](FDecidesContext DecidesContext)
			{
				TIfNoRuntimeError<TOptional<TNonNullPtr<ElementType>>> MaybeMaybeElement = InIterator->NextValue(verse::FExecutionContext::GetActiveContext(), DecidesContext);
				return MaybeMaybeElement ? *MaybeMaybeElement : TOptional<TNonNullPtr<ElementType>>{};
			});
		if (MaybeElement.IsSet())
		{
			OutElements.Add(MaybeElement.GetValue());
			continue;
		}
		break;
	}

	return OutElements;
}

TArray<TNonNullPtr<verse::entity>> FEntityRegistryUtil::ToArray(TInterfaceInstance<verse::entity_query_iterator_interface> InIterator)
{
	return InternalToArray<verse::entity_query_iterator_interface, verse::entity>(InIterator);
}

TArray<TNonNullPtr<verse::component>> FEntityRegistryUtil::ToArray(TInterfaceInstance<verse::component_query_iterator_interface> InIterator)
{
	return InternalToArray<verse::component_query_iterator_interface, verse::component>(InIterator);
}

template<class IteratorInterfaceType, class ElementType>
TSet<TNonNullPtr<ElementType>> InternalToSet(TInterfaceInstance<IteratorInterfaceType> InIterator)
{
	TSet<TNonNullPtr<ElementType>> OutElements;
	while (true)
	{
		TOptional<TNonNullPtr<ElementType>> MaybeElement = FDecidesContext::Transact([&](FDecidesContext DecidesContext)
			{
				TIfNoRuntimeError<TOptional<TNonNullPtr<ElementType>>> MaybeMaybeElement = InIterator->NextValue(verse::FExecutionContext::GetActiveContext(), DecidesContext);
				return MaybeMaybeElement ? *MaybeMaybeElement : TOptional<TNonNullPtr<ElementType>>{};
			});
		if (MaybeElement.IsSet())
		{
			OutElements.Add(MaybeElement.GetValue());
			continue;
		}
		break;
	}

	return OutElements;
}

TSet<TNonNullPtr<verse::entity>> FEntityRegistryUtil::ToSet(TInterfaceInstance<verse::entity_query_iterator_interface> InIterator)
{
	return InternalToSet<verse::entity_query_iterator_interface, verse::entity>(InIterator);
}

TSet<TNonNullPtr<verse::component>> FEntityRegistryUtil::ToSet(TInterfaceInstance<verse::component_query_iterator_interface> InIterator)
{
	return InternalToSet<verse::component_query_iterator_interface, verse::component>(InIterator);
}
