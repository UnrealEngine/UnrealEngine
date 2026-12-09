// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistry/PropertyContainerAccessor.h"

#include "Containers/Array.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/Greater.h"
#include "UObject/ObjectMacros.h"

namespace
{
	/** Copies of values of the element type of a container, since a value can point into the container, destroyed with this object. */
	class FCopiedElements
	{
	public:
		FCopiedElements(const FProperty* InElementProperty, TConstArrayView<const void*> Values)
			: ElementProperty(InElementProperty)
		{
			for (const void* Value : Values)
			{
				void* Element = ElementProperty->AllocateAndInitializeValue();
				PropertyAccessUtil::CopySinglePropertyValue(ElementProperty, Value, ElementProperty, Element);
				Elements.Add(Element);
			}
		}

		~FCopiedElements()
		{
			for (void* Element : Elements)
			{
				ElementProperty->DestroyAndFreeValue(Element);
			}
		}

		UE_NONCOPYABLE(FCopiedElements)

		TConstArrayView<void*> Get() const
		{
			return Elements;
		}

	private:
		const FProperty* ElementProperty;
		TArray<void*> Elements;
	};

	bool HoldsElement(const FProperty* ElementProperty, TConstArrayView<void*> Elements, const void* Element)
	{
		for (const void* HeldElement : Elements)
		{
			if (ElementProperty->Identical(HeldElement, Element))
			{
				return true;
			}
		}
		return false;
	}

	/** The helper of a set, and how it finds and removes an element by its hash. */
	struct FSetElementTraits
	{
		using HelperType = FScriptSetHelper;
		static int32 FindInternalIndex(HelperType& Helper, const void* Element) { return Helper.FindElementIndexFromHash(Element); }
		static void Remove(HelperType& Helper, const void* Element) { Helper.RemoveElement(Element); }
	};

	/** The helper of a map, and how it finds and removes an entry by the hash of its key. */
	struct FMapKeyTraits
	{
		using HelperType = FScriptMapHelper;
		static int32 FindInternalIndex(HelperType& Helper, const void* Key) { return Helper.FindMapPairIndexFromHash(Key); }
		static void Remove(HelperType& Helper, const void* Key) { Helper.RemovePair(Key); }
	};

	template <typename TraitsType, typename PropertyType>
	int32 FindHashedElement(const PropertyType* Property, const FPropertyContainerResolveFunc& ResolveFunc, const void* Element)
	{
		void* Value = ResolveFunc();
		if (!Value)
		{
			return INDEX_NONE;
		}
		typename TraitsType::HelperType Helper(Property, Value);
		const int32 InternalIndex = TraitsType::FindInternalIndex(Helper, Element);
		return InternalIndex == INDEX_NONE ? INDEX_NONE : Helper.FindLogicalIndex(InternalIndex);
	}

	template <typename TraitsType, typename PropertyType>
	EPropertyContainerAccessResult RemoveHashedElements(const PropertyType* Property, const FProperty* ElementProperty, const FPropertyContainerResolveFunc& ResolveFunc, const FPropertyContainerBuildChangeNotifyFunc& BuildChangeNotifyFunc, TConstArrayView<const void*> Values)
	{
		if (Property->HasAnyPropertyFlags(CPF_EditFixedSize))
		{
			return EPropertyContainerAccessResult::FixedSize;
		}
		FCopiedElements RemovedElements(ElementProperty, Values);

		for (const void* RemovedElement : RemovedElements.Get())
		{
			if (FindHashedElement<TraitsType>(Property, ResolveFunc, RemovedElement) == INDEX_NONE)
			{
				return EPropertyContainerAccessResult::ElementNotFound;
			}
		}

		for (const void* RemovedElement : RemovedElements.Get())
		{
			void* Value = ResolveFunc();
			if (!Value)
			{
				return EPropertyContainerAccessResult::ContainerLost;
			}
			typename TraitsType::HelperType Helper(Property, Value);
			// An element given twice is gone by its second turn.
			const int32 InternalIndex = TraitsType::FindInternalIndex(Helper, RemovedElement);
			if (InternalIndex == INDEX_NONE)
			{
				continue;
			}
			const TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayRemove, Helper.FindLogicalIndex(InternalIndex));
			PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
			TraitsType::Remove(Helper, RemovedElement);
			PropertyAccessUtil::EmitPostChangeNotify(ChangeNotify.Get(), false);
		}
		return EPropertyContainerAccessResult::Success;
	}
}

FPropertyArrayAccessor::FPropertyArrayAccessor(const FArrayProperty* InArrayProperty, FPropertyContainerResolveFunc InResolveFunc, FPropertyContainerBuildChangeNotifyFunc InBuildChangeNotifyFunc)
	: ArrayProperty(InArrayProperty)
	, ResolveFunc(MoveTemp(InResolveFunc))
	, BuildChangeNotifyFunc(MoveTemp(InBuildChangeNotifyFunc))
{
	check(ArrayProperty && ResolveFunc && BuildChangeNotifyFunc);
}

int32 FPropertyArrayAccessor::Num() const
{
	const void* ArrayValue = ResolveFunc();
	return ArrayValue ? FScriptArrayHelper(ArrayProperty, ArrayValue).Num() : 0;
}

EPropertyContainerAccessResult FPropertyArrayAccessor::Add(TConstArrayView<const void*> Values, int32 Index, TArray<int32>& OutAddedIndices)
{
	OutAddedIndices.Reset();
	const int32 NumBefore = Num();
	const int32 FirstIndex = Index == INDEX_NONE ? NumBefore : Index;
	if (FirstIndex < 0 || FirstIndex > NumBefore)
	{
		return EPropertyContainerAccessResult::IndexOutOfRange;
	}
	if (ArrayProperty->HasAnyPropertyFlags(CPF_EditFixedSize))
	{
		return EPropertyContainerAccessResult::FixedSize;
	}

	const FProperty* ElementProperty = ArrayProperty->Inner;
	FCopiedElements NewElements(ElementProperty, Values);

	int32 NumExpected = NumBefore;
	for (int32 ValueIndex = 0; ValueIndex < NewElements.Get().Num(); ++ValueIndex)
	{
		void* ArrayValue = ResolveFunc();
		if (!ArrayValue)
		{
			return EPropertyContainerAccessResult::ContainerLost;
		}
		FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayValue);
		bool bHasExpectedSize = ArrayHelper.Num() == NumExpected;
		if (bHasExpectedSize)
		{
			const int32 NewIndex = FirstIndex + ValueIndex;
			const TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayAdd, NewIndex);
			PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
			bHasExpectedSize = ArrayHelper.Num() == NumExpected;
			if (bHasExpectedSize)
			{
				ArrayHelper.InsertValues(NewIndex, 1);
				// In place before the notification, where an owner can rebuild the object that holds the array, as construction scripts do.
				PropertyAccessUtil::CopySinglePropertyValue(ElementProperty, NewElements.Get()[ValueIndex], ElementProperty, ArrayHelper.GetRawPtr(NewIndex));
				OutAddedIndices.Add(NewIndex);
			}
			PropertyAccessUtil::EmitPostChangeNotify(ChangeNotify.Get(), false);
		}
		if (!bHasExpectedSize)
		{
			return EPropertyContainerAccessResult::ContainerChangedDuringIteration;
		}
		++NumExpected;
	}
	return EPropertyContainerAccessResult::Success;
}

EPropertyContainerAccessResult FPropertyArrayAccessor::Remove(TConstArrayView<int32> Indices)
{
	if (ArrayProperty->HasAnyPropertyFlags(CPF_EditFixedSize))
	{
		return EPropertyContainerAccessResult::FixedSize;
	}

	const int32 NumBefore = Num();
	TArray<int32> SortedIndices;
	for (const int32 Index : Indices)
	{
		if (Index < 0 || Index >= NumBefore)
		{
			return EPropertyContainerAccessResult::IndexOutOfRange;
		}
		SortedIndices.AddUnique(Index);
	}

	// From the highest index down, so no index is shifted by an earlier removal.
	SortedIndices.Sort(TGreater<int32>());
	int32 NumExpected = NumBefore;
	for (const int32 Index : SortedIndices)
	{
		void* ArrayValue = ResolveFunc();
		if (!ArrayValue)
		{
			return EPropertyContainerAccessResult::ContainerLost;
		}
		FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayValue);
		bool bHasExpectedSize = ArrayHelper.Num() == NumExpected;
		if (bHasExpectedSize)
		{
			const TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayRemove, Index);
			PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
			bHasExpectedSize = ArrayHelper.Num() == NumExpected;
			if (bHasExpectedSize)
			{
				ArrayHelper.RemoveValues(Index, 1);
			}
			PropertyAccessUtil::EmitPostChangeNotify(ChangeNotify.Get(), false);
		}
		if (!bHasExpectedSize)
		{
			return EPropertyContainerAccessResult::ContainerChangedDuringIteration;
		}
		--NumExpected;
	}
	return EPropertyContainerAccessResult::Success;
}

FPropertySetAccessor::FPropertySetAccessor(const FSetProperty* InSetProperty, FPropertyContainerResolveFunc InResolveFunc, FPropertyContainerBuildChangeNotifyFunc InBuildChangeNotifyFunc)
	: SetProperty(InSetProperty)
	, ResolveFunc(MoveTemp(InResolveFunc))
	, BuildChangeNotifyFunc(MoveTemp(InBuildChangeNotifyFunc))
{
	check(SetProperty && ResolveFunc && BuildChangeNotifyFunc);
}

int32 FPropertySetAccessor::Num() const
{
	const void* SetValue = ResolveFunc();
	return SetValue ? FScriptSetHelper(SetProperty, SetValue).Num() : 0;
}

int32 FPropertySetAccessor::Find(const void* Value) const
{
	return FindHashedElement<FSetElementTraits>(SetProperty, ResolveFunc, Value);
}

EPropertyContainerAccessResult FPropertySetAccessor::Add(TConstArrayView<const void*> Values, TArray<int32>& OutAddedIndices)
{
	OutAddedIndices.Reset();
	if (SetProperty->HasAnyPropertyFlags(CPF_EditFixedSize))
	{
		return EPropertyContainerAccessResult::FixedSize;
	}
	FCopiedElements NewElements(SetProperty->ElementProp, Values);

	for (const void* NewElement : NewElements.Get())
	{
		void* SetValue = ResolveFunc();
		if (!SetValue)
		{
			return EPropertyContainerAccessResult::ContainerLost;
		}
		FScriptSetHelper SetHelper(SetProperty, SetValue);
		if (SetHelper.FindElementIndexFromHash(NewElement) != INDEX_NONE)
		{
			OutAddedIndices.Add(INDEX_NONE);
			continue;
		}
		// The position of the new element is only known once it is added, and a pre change notification carries no index.
		const TUniquePtr<FPropertyAccessChangeNotify> PreChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayAdd, SetHelper.Num());
		PropertyAccessUtil::EmitPreChangeNotify(PreChangeNotify.Get(), false);
		SetHelper.AddElement(NewElement);
		const int32 NewIndex = SetHelper.FindLogicalIndex(SetHelper.FindElementIndexFromHash(NewElement));
		OutAddedIndices.Add(NewIndex);
		const TUniquePtr<FPropertyAccessChangeNotify> PostChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayAdd, NewIndex);
		PropertyAccessUtil::EmitPostChangeNotify(PostChangeNotify.Get(), false);
	}
	return EPropertyContainerAccessResult::Success;
}

EPropertyContainerAccessResult FPropertySetAccessor::Remove(TConstArrayView<const void*> Values)
{
	return RemoveHashedElements<FSetElementTraits>(SetProperty, SetProperty->ElementProp, ResolveFunc, BuildChangeNotifyFunc, Values);
}

FPropertyMapAccessor::FPropertyMapAccessor(const FMapProperty* InMapProperty, FPropertyContainerResolveFunc InResolveFunc, FPropertyContainerBuildChangeNotifyFunc InBuildChangeNotifyFunc)
	: MapProperty(InMapProperty)
	, ResolveFunc(MoveTemp(InResolveFunc))
	, BuildChangeNotifyFunc(MoveTemp(InBuildChangeNotifyFunc))
{
	check(MapProperty && ResolveFunc && BuildChangeNotifyFunc);
}

int32 FPropertyMapAccessor::Num() const
{
	const void* MapValue = ResolveFunc();
	return MapValue ? FScriptMapHelper(MapProperty, MapValue).Num() : 0;
}

int32 FPropertyMapAccessor::Find(const void* Key) const
{
	return FindHashedElement<FMapKeyTraits>(MapProperty, ResolveFunc, Key);
}

EPropertyContainerAccessResult FPropertyMapAccessor::Add(TConstArrayView<const void*> Keys, TConstArrayView<const void*> Values, TArray<int32>& OutAddedIndices)
{
	check(Keys.Num() == Values.Num());
	OutAddedIndices.Reset();
	if (MapProperty->HasAnyPropertyFlags(CPF_EditFixedSize))
	{
		return EPropertyContainerAccessResult::FixedSize;
	}
	FCopiedElements NewKeys(MapProperty->KeyProp, Keys);
	FCopiedElements NewValues(MapProperty->ValueProp, Values);

	for (int32 KeyIndex = 0; KeyIndex < NewKeys.Get().Num(); ++KeyIndex)
	{
		const void* NewKey = NewKeys.Get()[KeyIndex];
		if (Find(NewKey) != INDEX_NONE || HoldsElement(MapProperty->KeyProp, NewKeys.Get().Left(KeyIndex), NewKey))
		{
			return EPropertyContainerAccessResult::DuplicateElement;
		}
	}

	for (int32 KeyIndex = 0; KeyIndex < NewKeys.Get().Num(); ++KeyIndex)
	{
		void* MapValue = ResolveFunc();
		if (!MapValue)
		{
			return EPropertyContainerAccessResult::ContainerLost;
		}
		FScriptMapHelper MapHelper(MapProperty, MapValue);
		const void* NewKey = NewKeys.Get()[KeyIndex];
		// The position of the new entry is only known once it is added, and a pre change notification carries no index.
		const TUniquePtr<FPropertyAccessChangeNotify> PreChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayAdd, MapHelper.Num());
		PropertyAccessUtil::EmitPreChangeNotify(PreChangeNotify.Get(), false);
		MapHelper.AddPair(NewKey, NewValues.Get()[KeyIndex]);
		const int32 NewIndex = MapHelper.FindLogicalIndex(MapHelper.FindMapPairIndexFromHash(NewKey));
		OutAddedIndices.Add(NewIndex);
		const TUniquePtr<FPropertyAccessChangeNotify> PostChangeNotify = BuildChangeNotifyFunc(EPropertyChangeType::ArrayAdd, NewIndex);
		PropertyAccessUtil::EmitPostChangeNotify(PostChangeNotify.Get(), false);
	}
	return EPropertyContainerAccessResult::Success;
}

EPropertyContainerAccessResult FPropertyMapAccessor::Remove(TConstArrayView<const void*> Keys)
{
	return RemoveHashedElements<FMapKeyTraits>(MapProperty, MapProperty->KeyProp, ResolveFunc, BuildChangeNotifyFunc, Keys);
}
