// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessDeclare.h"
#include "NessIndexUE.h"
#include "Concepts/SameAs.h"
#include <string_view>

#define UE_API NESSUOBJECT_API
namespace Ness::UE::Macro // Private helpers for UE_NESS_ bind macros
{

// USTRUCT that is reflected itself, unlike a non-USTRUCT that inherits StaticStruct() from a USTRUCT super like UEdGraphPin does
template<class T>
concept ReflectedStruct = ::UE::CUScriptStruct<T> && (!requires { typename T::ThisClass; } || ::UE::CSameAs<typename T::ThisClass, T>);

// Type that UE already reflects and Ness already names, i.e. a USTRUCT or UCLASS
template<class T>
concept Reflected = ReflectedStruct<T> || ::UE::CUObject<T>;

template<Enumeration E>
FEnumerator	IndexEnumerator(FAnsiStringView Name, E Value)
{
	return { FIds::IndexName(Name), ValueCast(Value) };
}

// Strip any scope and the F / T prefix from a stringified struct like UHT does for USTRUCTs, e.g. "NS::FOuter::FInner" -> "Inner"
//
// Not for enums, which keep their full name, nor for UObjects, which are named via reflection and have U / A / I prefixes
consteval const char* StripTypePrefix(const char* In)
{
	for (const char* It = In; *It && *It != '<'; ++It) // Scopes inside template arguments are part of the name
	{
		if (*It == ':')
		{
			In = It + 1;
		}
	}
	for (; *In == ' '; ++In) {}
	return In + (In[0] == 'F' || In[0] == 'T');
}
static_assert(std::string_view(StripTypePrefix("NS::FOuter :: FInner")) == "Inner");
static_assert(std::string_view(StripTypePrefix("NS::TOuter <NS::FInner>")) == "Outer <NS::FInner>");
static_assert(std::string_view(StripTypePrefix("UNotAnObject")) == "UNotAnObject");

// @param ScriptPackage	E.g. "/Script/Engine"
UE_API FType		IndexModuleType(FAnsiStringView ScriptPackage, FAnsiStringView Name);
UE_API FEnumId		DeclareEnum(FEnumId Id, EEnumMode Mode, ELeafWidth Width, TConstArrayView<FEnumerator> Enumerators);

// Check that a reflected type is schema-bound, which it must be before a custom binding replaces or extends its schema binding
UE_API void			CheckSchemaBound(FBindId Id);

template<Enumeration E, SIZE_T N, class NamesType>
FEnumId DeclareEnum(FEnumId Id, EEnumMode Mode, const NamesType& Names, const E (&Constants)[N])
{
	static_assert(std::tuple_size_v<NamesType> == N);
	FEnumerator Enumerators[N];
	for (SIZE_T Idx = 0; Idx < N; ++Idx)
	{
		Enumerators[Idx] = IndexEnumerator(ToAnsiView(Names[Idx]), Constants[Idx]);
	}
	return DeclareEnum(Id, Mode, LeafWidth<sizeof(E)>, Enumerators);
}

} // namespace Ness::UE::Macro
#undef UE_API
