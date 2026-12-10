// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "VplSharedTypes.h"
#include "uLang/Syntax/VstNode.h"
#include "Framework/Views/TableViewTypeTraits.h" 

template<typename ElementType, bool bInAllowDuplicateKeys /*= false*/>
struct TSRefKeyFuncs : BaseKeyFuncs<ElementType, ElementType, bInAllowDuplicateKeys>
{
	using KeyInitType = const ElementType&;
	using ElementInitType = const ElementType&;

	static FORCEINLINE KeyInitType GetSetKey(ElementInitType Element) { return Element; }
	static FORCEINLINE bool Matches(KeyInitType A, KeyInitType B) { return A == B; }
	static FORCEINLINE uint32 GetKeyHash(KeyInitType Key) { return ::PointerHash(Key.Get()); }
};

template <typename T>
struct TIsValidListItem<uLang::TSRef<T>>
{
	enum
	{
		Value = true
	};
};

template <typename T>
struct TListTypeTraits< uLang::TSRef<T> >
{
public:
	typedef uLang::TSPtr<T> NullableType;

	using MapKeyFuncs = TSRefMapKeyFuncs<uLang::TSRef<T>, TSharedRef<ITableRow>>;
	using MapKeyFuncsSparse = TSRefMapKeyFuncs<uLang::TSRef<T>, FSparseItemInfo>;
	using SetKeyFuncs = TSRefKeyFuncs<uLang::TSRef<T>, false>;

	template<typename U>
	static void AddReferencedObjects(FReferenceCollector&, TArray< uLang::TSRef<T> >&, TSet< uLang::TSRef<T>, SetKeyFuncs >&, TMap< const U*, uLang::TSRef<T> >&)
	{
	}

	static bool IsPtrValid(const uLang::TSPtr<T>& InPtr)
	{
		return InPtr.IsValid();
	}

	static void ResetPtr(uLang::TSPtr<T>& InPtr)
	{
		InPtr.Reset();
	}

	static uLang::TSPtr<T> MakeNullPtr()
	{
		return uLang::TSPtr<T>();
	}

	static uLang::TSRef<T> NullableItemTypeConvertToItemType(const uLang::TSPtr<T>& InPtr)
	{
		return InPtr.AsRef();
	}

	static FString DebugDump(const uLang::TSRef<T> InPtr)
	{
		return FString::Printf(TEXT("0x%08x"), InPtr.Get());
	}

	class SerializerType {};
};

template <typename T>
struct TIsValidListItem<Verse::Vst::TNodeRef<T>>
{
	enum
	{
		Value = true
	};
};

template <typename T>
struct TListTypeTraits< Verse::Vst::TNodeRef<T> >
{
public:
	typedef Verse::Vst::TNodePtr<T> NullableType;

	using MapKeyFuncs = TSRefMapKeyFuncs<Verse::Vst::TNodeRef<T>, TSharedRef<ITableRow>>;
	using MapKeyFuncsSparse = TSRefMapKeyFuncs<Verse::Vst::TNodeRef<T>, FSparseItemInfo>;
	using SetKeyFuncs = TSRefKeyFuncs<Verse::Vst::TNodeRef<T>, false>;

	template<typename U>
	static void AddReferencedObjects(FReferenceCollector&, TArray< Verse::Vst::TNodeRef<T> >&, TSet< Verse::Vst::TNodeRef<T>, SetKeyFuncs >&, TMap< const U*, Verse::Vst::TNodeRef<T> >&)
	{
	}

	static bool IsPtrValid(const Verse::Vst::TNodePtr<T>& InPtr)
	{
		return InPtr.IsValid();
	}

	static void ResetPtr(Verse::Vst::TNodePtr<T>& InPtr)
	{
		InPtr.Reset();
	}

	static Verse::Vst::TNodePtr<T> MakeNullPtr()
	{
		return Verse::Vst::TNodePtr<T>();
	}

	static Verse::Vst::TNodeRef<T> NullableItemTypeConvertToItemType(const Verse::Vst::TNodePtr<T>& InPtr)
	{
		return InPtr.AsRef();
	}

	static FString DebugDump(const Verse::Vst::TNodeRef<T> InPtr)
	{
		return FString::Printf(TEXT("0x%08llx"), InPtr.Get());
	}

	class SerializerType {};
};
