// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/LinkedListBuilder.h"
#include "UObject/ObjectPtr.h"

template<typename InElementType>
struct TObjectPtrLinkedListBuilderNextLink
{
	using ElementType = InElementType;

	[[nodiscard]] FORCEINLINE static auto GetNextPtr(ElementType& Element)
	{
		return &(Element.Next);
	}
};

/**
 * Single linked list builder for some cases where we want to migrate from raw ptrs to TObjectPtr
 * In the existing cases, the start ptr is TObjectPtr and the links are raw pointers. 
 * We wish to migrate the links to TObjectPtr.
 */
template<typename InElementType, typename InLinkAccessor = TObjectPtrLinkedListBuilderNextLink<InElementType>>
struct TObjectPtrLinkedListBuilder
{
public:
	using ElementType = InElementType;
	using LinkAccessor = InLinkAccessor;

	UE_NONCOPYABLE(TObjectPtrLinkedListBuilder);

private:
	FORCEINLINE void WriteEndPtr(InElementType* NewValue)
	{
		// Do not overwrite the same value to avoid dirtying the cache and
		// also prevent TSAN from thinking we are messing around with existing data.
		if (*EndPtr != NewValue)
		{
			*EndPtr = NewValue;
		}
	}
public:

    // Allow construction from raw ptr because call sites were handling the type mismatch between
    // the head and next ptrs in lists by converting the TObjectPtr to a raw ptr with MutableView.
	[[nodiscard]] explicit TObjectPtrLinkedListBuilder(ElementType** ListStartPtr) 
        : StartPtr(reinterpret_cast<TObjectPtr<ElementType>*>(ListStartPtr))
        , EndPtr(StartPtr)
	{
		check(ListStartPtr);
	}

	[[nodiscard]] explicit TObjectPtrLinkedListBuilder(TObjectPtr<ElementType>* ListStartPtr) 
        : StartPtr(ListStartPtr)
        , EndPtr(ListStartPtr)
	{
		check(ListStartPtr);
	}

	// Move builder back to start and prepare for overwriting
	// It only changes state of builder, use NullTerminate() to mark list as empty!
	FORCEINLINE void Restart()
	{
		EndPtr = StartPtr;
	}

	// Append element, don't touch next link
	FORCEINLINE void AppendNoTerminate(ElementType& Element)
	{
		WriteEndPtr(&Element);
		EndPtr = LinkAccessor::GetNextPtr(Element);
	}

	// Append element and mark it as last
	FORCEINLINE void AppendTerminated(ElementType& Element)
	{
		AppendNoTerminate(Element);
		NullTerminate();
	}

	FORCEINLINE void Remove(ElementType& Element)
	{
		TObjectPtr<ElementType>* PrevIt = StartPtr;
		for (TObjectPtr<ElementType> It = *StartPtr; It; It = GetNext(*It))
		{
			if (It == &Element)
			{
				TObjectPtr<ElementType>& ElementNextRef = GetNextRef(Element);
				*PrevIt = ElementNextRef;
				ElementNextRef = nullptr;
				break;
			}

			PrevIt = &It;
		}
	}

	// Mark end of the list
	FORCEINLINE void NullTerminate()
	{
		WriteEndPtr(nullptr);
	}

	FORCEINLINE void MoveToEnd()
	{
		for (TObjectPtr<ElementType> It = *StartPtr; It; It = GetNext(*It))
		{
			EndPtr = LinkAccessor::GetNextPtr(*It);
		}
	}

	FORCEINLINE bool MoveToNext()
	{
		if (*EndPtr)
		{
			EndPtr = LinkAccessor::GetNextPtr(**EndPtr);
			return true;
		}

		return false;
	}

	[[nodiscard]] FORCEINLINE ElementType* GetNext(ElementType& Element) const
	{
		return GetNextRef(Element);
	}

	[[nodiscard]] FORCEINLINE ElementType* GetListStart() const
	{
		return *StartPtr;
	}

	[[nodiscard]] FORCEINLINE ElementType* GetListEnd() const
	{
		return *EndPtr;
	}

private:
	[[nodiscard]] FORCEINLINE TObjectPtr<ElementType>& GetNextRef(ElementType& Element) const
	{
		return *LinkAccessor::GetNextPtr(Element);
	}

	TObjectPtr<ElementType>* StartPtr;
	TObjectPtr<ElementType>* EndPtr;
};