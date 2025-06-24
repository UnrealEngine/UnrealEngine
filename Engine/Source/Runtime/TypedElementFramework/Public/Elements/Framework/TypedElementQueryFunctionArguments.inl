// Copyright Epic Games, Inc. All Rights Reserved.

#include <functional>
#include <type_traits>

namespace UE::Editor::DataStorage::Queries::Private
{
	template<EArgumentFlags TypeFlag, int32 Index>
	constexpr int32 FirstIndexOfTypeImpl()
	{
		return -1;
	}

	template<EArgumentFlags TypeFlag, int32 Index, typename Arg, typename... Args>
	constexpr int32 FirstIndexOfTypeImpl()
	{
		if constexpr (EnumHasAnyFlags(TArgument<Arg>::Flags, TypeFlag))
		{
			return Index;
		}
		else
		{
			return FirstIndexOfTypeImpl<TypeFlag, Index + 1, Args...>();
		}
	}

	template<typename... Args>
	template<EArgumentFlags TypeFlag>
	constexpr int32 TArgumentInfo<Args...>::FirstIndexOfType()
	{
		return FirstIndexOfTypeImpl<TypeFlag, 0, Args...>();
	}

	template<typename... Args>
	void TArgumentInfo<Args...>::SetContext(ArgumentList& Arguments, IContextContract& Contract)
	{
		Arguments.template Get<ContextIndex>() = typename TTupleElement<ContextIndex, ArgumentList>::Type(Contract);
	}

	template<typename... Args>
	template<EArgumentFlags Flags>
	constexpr int32 TArgumentInfo<Args...>::CountColumns()
	{
		return (0 + ... + (EnumHasAllFlags(TArgument<Args>::Flags, Flags) ? 1 : 0));
	}

	template<typename... Args>
	constexpr int32 TArgumentInfo<Args...>::CountConstColumns()
	{
		return CountColumns<EArgumentFlags::IsConst | EArgumentFlags::Type_Column>();
	}
			
	template<typename... Args>
	constexpr int32 TArgumentInfo<Args...>::CountMutableColumns()
	{
		return CountColumns<EArgumentFlags::IsMutable | EArgumentFlags::Type_Column>();
	}

	template<typename... Args>
	template<EArgumentFlags Flags>
	TConstArrayView<const UScriptStruct*> TArgumentInfo<Args...>::ListColumns()
	{
		constexpr int32 ColumnCount = CountColumns<Flags>();
		if constexpr (ColumnCount > 0)
		{
			static TConstArrayView<const UScriptStruct*> Result =
				[&]()
				{
					static const UScriptStruct* Columns[ColumnCount];
					int32 Index = 0;
					(
						[&]
						{
							if constexpr (EnumHasAllFlags(TArgument<Args>::Flags, Flags))
							{
								Columns[Index++] = TArgument<Args>::ColumnType::StaticStruct();
							}
						}(), ...
					);

					return TConstArrayView<const UScriptStruct*>(Columns, ColumnCount);
				}();
			return Result;
		}
		else
		{
			return TConstArrayView<const UScriptStruct*>();
		}
	}

	template<typename... Args>
	TConstArrayView<const UScriptStruct*> TArgumentInfo<Args...>::ListConstColumns()
	{
		return ListColumns<EArgumentFlags::IsConst | EArgumentFlags::Type_Column>();
	}

	template<typename... Args>
	TConstArrayView<const UScriptStruct*> TArgumentInfo<Args...>::ListMutableColumns()
	{
		return ListColumns<EArgumentFlags::IsMutable | EArgumentFlags::Type_Column>();
	}

	template<typename... Args>
	void TArgumentInfo<Args...>::SetConstColumns(ArgumentList& Arguments, TConstArrayView<const void*> Columns)
	{
		const void* const* ColumnIt = Columns.GetData();
		([&]{
				if constexpr (EnumHasAllFlags(TArgument<Args>::Flags, EArgumentFlags::IsConst | EArgumentFlags::Type_Column))
				{
					using ArgumentType = TArgument<Args>;
					Arguments.template Get<typename ArgumentType::ArgumentType>() = static_cast<typename ArgumentType::PointerCastType>(*ColumnIt++);
				}
			}(), ...);
	}

	template<typename... Args>
	void TArgumentInfo<Args...>::SetMutableColumns(ArgumentList& Arguments, TConstArrayView<void*> Columns)
	{
		void* const* ColumnIt = Columns.GetData();
		([&]{
				if constexpr (EnumHasAllFlags(TArgument<Args>::Flags, EArgumentFlags::IsMutable | EArgumentFlags::Type_Column))
				{
					using ArgumentType = TArgument<Args>;
					Arguments.template Get<typename ArgumentType::ArgumentType>() = static_cast<typename ArgumentType::PointerCastType>(*ColumnIt++);
				}
			}(), ...);
	}
} // namespace UE::Editor::DataStorage::Queries::Private
