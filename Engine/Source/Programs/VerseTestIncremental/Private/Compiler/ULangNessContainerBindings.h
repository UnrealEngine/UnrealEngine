// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "QueryEngine/NessBlob.h"

#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"
#include "NessBind.h"
#include "NessCtti.h"

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Misc/Optional.h"

#include <string_view>

namespace Ness
{
template <typename T>
struct TULangArrayBinding : IItemRangeBinding
{
	using SizeType = int32;
	using ItemType = T;
	using IItemRangeBinding::IItemRangeBinding;
	inline static constexpr std::string_view RangeBindName = "ULangArray";

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		uLang::TArray<T>& Array = Ctx.Request.template GetRange<uLang::TArray<T>>();
		const int32 Num = IntCastChecked<int32>(Ctx.Request.NumTotal());

		// Items are made again, as a struct item may leave out members that equal their default.
		Array.Empty(Num);
		Array.AddDefaulted(Num);
		Ctx.Items.Set(Array.GetData(), Ctx.Request.NumTotal());
	}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const uLang::TArray<T>& Array = Ctx.Request.template GetRange<uLang::TArray<T>>();
		Ctx.Items.SetAll(Array.GetData(), static_cast<uint64>(Array.Num()));
	}
};

template <typename T>
struct TULangOptionalBinding : IItemRangeBinding
{
	using SizeType = bool;
	using ItemType = T;
	using IItemRangeBinding::IItemRangeBinding;
	inline static constexpr std::string_view RangeBindName = "ULangOptional";

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		uLang::TOptional<T>& Optional = Ctx.Request.template GetRange<uLang::TOptional<T>>();
		if (Ctx.Request.NumTotal() == 0)
		{
			Optional.Reset();
			return;
		}

		Optional.Emplace();
		Ctx.Items.Set(&Optional.GetValue(), 1);
	}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const uLang::TOptional<T>& Optional = Ctx.Request.template GetRange<uLang::TOptional<T>>();
		Ctx.Items.SetAll(Optional.IsSet() ? &Optional.GetValue() : nullptr, Optional.IsSet() ? 1 : 0);
	}
};

template <typename T> struct TRangeBind<uLang::TArray<T>> { using Type = TULangArrayBinding<T>; };
template <typename T> struct TRangeBind<uLang::TOptional<T>> { using Type = TULangOptionalBinding<T>; };
} // namespace Ness

template <typename TElement>
struct TBindNessMember<uLang::TArray<TElement>>
{
	static void Bind() { TBindNessMember<TElement>::Bind(); }
};

template <typename TValue>
struct TBindNessMember<uLang::TOptional<TValue>>
{
	static void Bind() { TBindNessMember<TValue>::Bind(); }
};
