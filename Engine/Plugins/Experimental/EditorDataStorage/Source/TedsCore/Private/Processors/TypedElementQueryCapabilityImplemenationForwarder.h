// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryContract.h"
#include "Elements/Framework/TypedElementQueryFunctionArgumentTypes.h"

namespace UE::Editor::DataStorage::Queries::Private
{
	// Because the original context has a different inheritance hierarchy than the new query context implementations can't
	// be directly used in the various IQueryContext implementation. This wrapper can be used to bridge the two until
	// the new query context can fully replace the original query context.

	template<typename Interface, typename... Implementations> struct TImplementationForwarder
	{
		static_assert(sizeof...(Implementations) < 0,
			"Specialization for query context forwards missing. The most likely reason is the addition of a new query "
			"context capability that wasn't specialized.");
	};

	template<typename Interface>
	struct TImplementationForwarder<Interface> : Interface
	{
	};

#define ArgTypeName(Type, Name) Type Name
#define ArgName(Type, Name) Name

#define Function0(Capability, Return, Function) virtual Return Function() \
	{ return Implementation:: Function (); }
#define Function1(Capability, Return, Function, Arg1) virtual Return Function(ArgTypeName Arg1 ) override \
	{ return Implementation:: Function (ArgName Arg1 ); }
#define Function2(Capability, Return, Function, Arg1, Arg2) virtual Return Function(ArgTypeName Arg1 , ArgTypeName Arg2 ) override \
	{ return Implementation:: Function (ArgName Arg1 , ArgName Arg2 ); }
#define Function3(Capability, Return, Function, Arg1, Arg2, Arg3) virtual Return Function(ArgTypeName Arg1 , ArgTypeName Arg2 , ArgTypeName Arg3 ) override \
	{ return Implementation:: Function (ArgName Arg1 , ArgName Arg2 , ArgName Arg3); }
#define Function4(Capability, Return, Function, Arg1, Arg2, Arg3, Arg4) virtual Return Function(ArgTypeName Arg1 , ArgTypeName Arg2 , ArgTypeName Arg3 , ArgTypeName Arg4 ) override \
	{ return Implementation:: Function (ArgName Arg1 , ArgName Arg2 , ArgName Arg3 , ArgName Arg4); }

#define ConstFunction0(Capability, Return, Function) virtual Return Function() const \
	{ return Implementation:: Function (); }
#define ConstFunction1(Capability, Return, Function, Arg1) virtual Return Function(ArgTypeName Arg1 ) const override \
	{ return Implementation:: Function (ArgName Arg1 ); }
#define ConstFunction2(Capability, Return, Function, Arg1, Arg2) virtual Return Function(ArgTypeName Arg1 , ArgTypeName Arg2 ) const override \
	{ return Implementation:: Function (ArgName Arg1 , ArgName Arg2 ); }
#define ConstFunction3(Capability, Return, Function, Arg1, Arg2, Arg3) virtual Return Function(ArgTypeName Arg1 , ArgTypeName Arg2 , ArgTypeName Arg3 ) const override \
	{ return Implementation:: Function (ArgName Arg1 , ArgName Arg2 , ArgName Arg3); }
#define ConstFunction4(Capability, Return, Function, Arg1, Arg2, Arg3, Arg4) virtual Return Function(ArgTypeName Arg1 , ArgTypeName Arg2 , ArgTypeName Arg3 , ArgTypeName Arg4 ) const override \
	{ return Implementation:: Function (ArgName Arg1 , ArgName Arg2 , ArgName Arg3 , ArgName Arg4); }

#define CapabilityStart(Capability, Flags) \
	template<typename Interface, typename Implementation, typename... Implementations> requires std::is_base_of_v< Queries:: Capability , Implementation> \
	struct TImplementationForwarder< Interface, Implementation, Implementations...> : Implementation, TImplementationForwarder<Interface, Implementations...> \
	{ 

#define CapabilityEnd(Capability) \
	}; \
	
#include "Elements/Framework/TypedElementQueryCapabilities.inl"

#undef ArgTypeName
#undef ArgName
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
} // namespace UE::Editor::DataStorage::Queries::Private