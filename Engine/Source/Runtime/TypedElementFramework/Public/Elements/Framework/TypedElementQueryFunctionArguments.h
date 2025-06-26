// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementQueryCapabilityForwarder.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/Tuple.h"

class UScriptStruct;

namespace UE::Editor::DataStorage::Queries::Private
{
	template<typename T> concept ContextType = std::is_base_of_v<FQueryContext, T>;

	enum class EArgumentFlags
	{
		IsConst = 1 << 0,
		IsMutable = 1 << 1,
		BatchArgument = 1 << 2,

		Type_Context = 1 << 3,
		Type_RowHandle = 1 << 4,
		Type_Column = 1 << 5,
	};
	ENUM_CLASS_FLAGS(EArgumentFlags)

	template<typename T>
	struct TPointerForwarder
	{
		TPointerForwarder() = default;
		TPointerForwarder(T* Value) : Value(Value) {}
		TPointerForwarder& operator=(T* InValue) { Value = InValue; return *this; }

		operator T& () const { return *Value; }
		T* operator->() const { return Value; }

		T* Value = nullptr;
	};
	
	template<typename T>
	struct TArgument
	{
		static_assert(!std::is_same_v<T, void>, "Unsupported argument type for query callback.");
	};

	// Context type
	template<typename T> requires ContextType<T>
	struct TArgument<const T&>
	{
		constexpr static EArgumentFlags Flags = EArgumentFlags::IsConst | EArgumentFlags::Type_Context;
		using ArgumentType = T;
		using ColumnType = void;
		using PointerCastType = void*;
	};

	template<typename T> requires ContextType<T>
	struct TArgument<T&>
	{
		constexpr static EArgumentFlags Flags = EArgumentFlags::IsMutable | EArgumentFlags::Type_Context;
		using ArgumentType = T;
		using ColumnType = void;
		using PointerCastType = void*;
	};

	// Column types

	template<typename T> requires TColumnType<T>
	struct TArgument<const T&>
	{
		constexpr static EArgumentFlags Flags = EArgumentFlags::IsConst | EArgumentFlags::Type_Column;
		using ArgumentType = TPointerForwarder<const T>;
		using ColumnType = T;
		using PointerCastType = const T*;
	};

	template<typename T> requires TColumnType<T>
	struct TArgument<T&>
	{
		constexpr static EArgumentFlags Flags = EArgumentFlags::IsMutable | EArgumentFlags::Type_Column;
		using ArgumentType = TPointerForwarder<T>;
		using ColumnType = T;
		using PointerCastType = T*;
	};

	template<int32 Index, typename Tuple>
	struct TIndexToTypeImpl
	{
		using Type = typename TTupleElement<Index, Tuple>::Type;
	};

	template<typename Tuple>
	struct TIndexToTypeImpl<-1, Tuple>
	{
		using Type = void;
	};
	template<int32 Index, typename Tuple>
	using TIndexToType = typename TIndexToTypeImpl<Index, Tuple>::Type;

	template<typename... Args>
	struct TArgumentInfo
	{
	private:
		template<EArgumentFlags TypeFlag>
		constexpr static int32 FirstIndexOfType();

		template<EArgumentFlags Flags>
		constexpr static int32 CountColumns();

		template<EArgumentFlags Flags>
		static TConstArrayView<const UScriptStruct*> ListColumns();
	
	public:
		using ArgumentList = TTuple<typename TArgument<Args>::ArgumentType...>;

		constexpr static int32 ContextIndex = FirstIndexOfType<EArgumentFlags::Type_Context>();
		using ContextType = TIndexToType<ContextIndex, ArgumentList>;
		static void SetContext(ArgumentList& Arguments, IContextContract& Contract);

		constexpr static int32 CountConstColumns();
		constexpr static int32 CountMutableColumns();
		static TConstArrayView<const UScriptStruct*> ListConstColumns();
		static TConstArrayView<const UScriptStruct*> ListMutableColumns();
		static void SetConstColumns(ArgumentList& Arguments, TConstArrayView<const void*> Columns);
		static void SetMutableColumns(ArgumentList& Arguments, TConstArrayView<void*> Columns);
	};
} // namespace UE::Editor::DataStorage::Queries::Private

#include "Elements/Framework/TypedElementQueryFunctionArguments.inl"
