// Copyright Epic Games, Inc. All Rights Reserved.

#include <type_traits>
#include "Containers/StringFwd.h"
#include "DataStorage/CommonTypes.h"

namespace UE::Editor::DataStorage::Queries
{
	namespace Private
	{
		template<ContextCapability RequestedCapability, typename... ImplementationTypes>
		struct FindImplementationType
		{ 
			using Type = void;
		};

		template<ContextCapability RequestedCapability, typename ImplementationType, typename... ImplementationTypes>
		struct FindImplementationType<RequestedCapability, ImplementationType, ImplementationTypes...> {
			using Type = std::conditional_t<
				std::is_base_of_v<ImplementsContextCapability<RequestedCapability>, ImplementationType>,
				ImplementationType,
				typename FindImplementationType<RequestedCapability, ImplementationTypes...>::Type
			>;
		};

		template<ContextCapability RequestedCapability, typename... ImplementationTypes>
		using ImplementationType = typename FindImplementationType<RequestedCapability, ImplementationTypes...>::Type;
	}

	template<typename EnvironmentType, typename... ImplementationTypes>
	TQueryContextImpl<EnvironmentType, ImplementationTypes...>::TQueryContextImpl(EnvironmentType& Environment)
		: Environment(Environment)
	{
	}


	template<typename EnvironmentType, typename... ImplementationTypes>
	template<ContextCapability RequestedCapability>
	constexpr bool TQueryContextImpl<EnvironmentType, ImplementationTypes...>::SupportsCapability()
	{
		return (std::is_base_of_v<ImplementsContextCapability<RequestedCapability>, ImplementationTypes> || ...);
	}

	template<typename EnvironmentType, typename... ImplementationTypes>
	bool TQueryContextImpl<EnvironmentType, ImplementationTypes...>::SupportsCapability(const FName& Capability)
	{
		return ((Capability == ImplementationTypes::Name) || ...);
	}

	template<typename EnvironmentType, typename... ImplementationTypes>
	constexpr bool TQueryContextImpl<EnvironmentType, ImplementationTypes...>::SupportsCapability(int32 CapabilityId)
	{
		return ((CapabilityId == ImplementationTypes::Id) || ...);
	}


	// Use a macro for this since it's impossible to do with a template since the function pointer that would be needed might not exist.
	// The macro also has the added benefit that it can print the function name for better reporting.
#define CallFunction(Capability, ReturnValue, FunctionName, ...) \
	if constexpr (SupportsCapability<Capability>()) \
	{ \
		using ImplementationType = Private::ImplementationType<Capability, ImplementationTypes...>; \
		constexpr bool bFunctionFound = requires() \
				{ \
					{ ImplementationType:: FunctionName (Environment __VA_OPT__(,) __VA_ARGS__ ) } -> UE::CSameAs< ReturnValue >; \
				}; \
		static_assert(bFunctionFound, "Function '" #FunctionName "' in capability '" #Capability "' is missing from the implementation." ); \
		return ImplementationType:: FunctionName ( Environment __VA_OPT__(,) __VA_ARGS__ ); \
	} \
	else \
	{ \
		checkf(false, TEXT("Function '" #FunctionName "' in capability '" #Capability "' is not supported by the current query context implementation.")); \
		return UE::MakeDefault< ReturnValue >(); \
	}

#define ArgTypeName(Type, Name) Type Name
#define ArgName(Type, Name) Name
#define ForwardArg(Type, Name) Forward< Type >( Name )

#define FunctionCommon(ReturnType) \
	template<typename EnvironmentType, typename... ImplementationTypes> \
	ReturnType TQueryContextImpl<EnvironmentType, ImplementationTypes...>::

#define CapabilityStart(Capability, Flags)

#define Function0(Capability, Return, Function) \
	FunctionCommon(Return) Function() \
	{ \
		CallFunction(Capability, Return, Function ) \
	}
#define Function1(Capability, Return, Function, Arg1) \
	FunctionCommon(Return) Function(ArgTypeName Arg1) \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1 ) \
	}
#define Function2(Capability, Return, Function, Arg1, Arg2) \
	FunctionCommon(Return) Function(ArgTypeName Arg1, ArgTypeName Arg2) \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1, ForwardArg Arg2 ) \
	}
#define Function3(Capability, Return, Function, Arg1, Arg2, Arg3) \
	FunctionCommon(Return) Function(ArgTypeName Arg1, ArgTypeName Arg2, ArgTypeName Arg3) \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1, ForwardArg Arg2, ForwardArg Arg3 ) \
	}
#define Function4(Capability, Return, Function, Arg1, Arg2, Arg3, Arg4) \
	FunctionCommon(Return) Function(ArgTypeName Arg1, ArgTypeName Arg2, ArgTypeName Arg3, ArgTypeName Arg4) \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1, ForwardArg Arg2, ForwardArg Arg3, ForwardArg Arg4 ) \
	}

#define ConstFunction0(Capability, Return, Function) \
	FunctionCommon(Return) Function() const \
	{ \
		CallFunction(Capability, Return, Function ) \
	}
#define ConstFunction1(Capability, Return, Function, Arg1) \
	FunctionCommon(Return) Function(ArgTypeName Arg1) const \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1 ) \
	}
#define ConstFunction2(Capability, Return, Function, Arg1, Arg2) \
	FunctionCommon(Return) Function(ArgTypeName Arg1, ArgTypeName Arg2) const \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1, ForwardArg Arg2 ) \
	}
#define ConstFunction3(Capability, Return, Function, Arg1, Arg2, Arg3) \
	FunctionCommon(Return) Function(ArgTypeName Arg1, ArgTypeName Arg2, ArgTypeName Arg3) const \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1, ForwardArg Arg2, ForwardArg Arg3 ) \
	}
#define ConstFunction4(Capability, Return, Function, Arg1, Arg2, Arg3, Arg4) \
	FunctionCommon(Return) Function(ArgTypeName Arg1, ArgTypeName Arg2, ArgTypeName Arg3, ArgTypeName Arg4) const \
	{ \
		CallFunction(Capability, Return, Function, ForwardArg Arg1, ForwardArg Arg2, ForwardArg Arg3, ForwardArg Arg4 ) \
	}

#define CapabilityEnd(Capability)

#include "Elements/Framework/TypedElementQueryCapabilities.inl"

#undef ArgTypeName
#undef ArgName
#undef ForwardArg
#undef FunctionCommon
#undef Function0
#undef Function1
#undef Function2
#undef Function3
#undef Function4
#undef ConstFunction0
#undef ConstFunction1
#undef ConstFunction2
#undef ConstFunction3
#undef ConstFunction4
#undef CapabilityStart
#undef CapabilityEnd
#undef CallFunction

	//
	// Generic access
	
	template<typename EnvironmentType, typename... ImplementationTypes>
	TConstArrayView<FName> TQueryContextImpl<EnvironmentType, ImplementationTypes...>::StaticGetSupportedCapabilities()
	{
		static_assert(sizeof...(ImplementationTypes) > 0,
			"At least one context capability needs to be implemented to work with a query context contract.");

		static TArray<FName> Result = { ImplementationTypes::Name... };
		return Result;
	}

	template<typename EnvironmentType, typename... ImplementationTypes>
	TConstArrayView<FName> TQueryContextImpl<EnvironmentType, ImplementationTypes...>::GetSupportedCapabilities() const
	{
		return StaticGetSupportedCapabilities();
	}
}
// namespace UE::Editor::DataStorage::Queries
