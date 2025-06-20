// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/LinkedListBuilder.h"
#include "UObject/ObjectPtr.h"

template<typename InElementType>
struct TObjectPtrLinkedListBuilderNextLink
{
	using ElementType = InElementType;

	[[nodiscard]] UE_FORCEINLINE_HINT static auto GetNextPtr(ElementType& Element)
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
	UE_FORCEINLINE_HINT void WriteEndPtr(InElementType* NewValue)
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
	UE_FORCEINLINE_HINT void Restart()
	{
		EndPtr = StartPtr;
	}

	// Append element, don't touch next link
	UE_FORCEINLINE_HINT void AppendNoTerminate(ElementType& Element)
	{
		WriteEndPtr(&Element);
		EndPtr = LinkAccessor::GetNextPtr(Element);
	}

	// Append element and mark it as last
	UE_FORCEINLINE_HINT void AppendTerminated(ElementType& Element)
	{
		AppendNoTerminate(Element);
		NullTerminate();
	}

	UE_FORCEINLINE_HINT void Remove(ElementType& Element)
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
	UE_FORCEINLINE_HINT void NullTerminate()
	{
		WriteEndPtr(nullptr);
	}

	UE_FORCEINLINE_HINT void MoveToEnd()
	{
		for (TObjectPtr<ElementType> It = *StartPtr; It; It = GetNext(*It))
		{
			EndPtr = LinkAccessor::GetNextPtr(*It);
		}
	}

	UE_FORCEINLINE_HINT bool MoveToNext()
	{
		if (*EndPtr)
		{
			EndPtr = LinkAccessor::GetNextPtr(**EndPtr);
			return true;
		}

		return false;
	}

	[[nodiscard]] UE_FORCEINLINE_HINT ElementType* GetNext(ElementType& Element) const
	{
		return GetNextRef(Element);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT ElementType* GetListStart() const
	{
		return *StartPtr;
	}

	[[nodiscard]] UE_FORCEINLINE_HINT ElementType* GetListEnd() const
	{
		return *EndPtr;
	}

private:
	[[nodiscard]] UE_FORCEINLINE_HINT TObjectPtr<ElementType>& GetNextRef(ElementType& Element) const
	{
		return *LinkAccessor::GetNextPtr(Element);
	}

	TObjectPtr<ElementType>* StartPtr;
	TObjectPtr<ElementType>* EndPtr;
};