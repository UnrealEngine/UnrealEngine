// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"
#include "NessBind.h"
#include "NessBindCtti.h"
#include "NessBindUECore.h"
#include "NessCtti.h"
#include "NessDeclare.h"
#include "NessIndex.h"
#include "NessCoreBindings.h"
#include "NessTypes.h"
#include "UObject/NameTypes.h"

#include <type_traits>

// Ness state shared by every save and load in the process
struct FNessGlobals
{
	Ness::TIdIndexer<Ness::UE::FSensitiveName> Names;
	Ness::FDebugIds Debug{Names};
	Ness::FEnumDeclarations Enums{Debug};
	Ness::FSchemaBindings Schemas{Debug};
	Ness::FCustomBindingsBottom Customs{Debug};
};

FNessGlobals& GetNessGlobals();

struct FNessIds
{
	static Ness::FNameId IndexName(FAnsiStringView Name) { return GetNessGlobals().Names.MakeName(FName(Name)); }
	static Ness::FMemberId IndexMember(FAnsiStringView Name) { return GetNessGlobals().Names.NameMember(FName(Name)); }
	static Ness::FMemberId IndexNumeral(uint16 Numeral) { return GetNessGlobals().Names.IndexMemberNumeral(Numeral); }
	static Ness::FNumeralSequence IndexNumerals(uint32 Num) { return GetNessGlobals().Names.IndexMemberNumerals(Num); }
	static Ness::FConcreteTypenameId IndexTypename(FAnsiStringView Name) { return GetNessGlobals().Names.NameType(FName(Name)); }
	static Ness::FConcreteTypenameId IndexDecimal(uint64 Parameter) { return GetNessGlobals().Names.IndexTypenameDecimal(Parameter); }
	static Ness::FFlatScopeId IndexScope(FAnsiStringView Name) { return GetNessGlobals().Names.NameScope(FName(Name)); }
	static Ness::FEnumId IndexEnum(Ness::FType Type) { return GetNessGlobals().Names.IndexEnum(Type); }
	static Ness::FStructId IndexStruct(Ness::FType Type) { return GetNessGlobals().Names.IndexStruct(Type); }
	static Ness::FFlatScopeId IndexNamespace(FAnsiStringView Name) { return IndexScope(Name); }
	static Ness::FIdIndexerBase& GetIndexer() { return GetNessGlobals().Names; }

	template <class Typename>
	static Ness::FScopeId GetOuterScope() { return Ness::NoId; }
};

// Pass to Ness::TScopedStructBinding to bind a reflected struct
struct FNessRuntime
{
	using Ids = FNessIds;

	template <class T>
	using CustomBindings = Ness::TCustomBind<T>;

	static Ness::FEnumDeclarations& GetEnums() { return GetNessGlobals().Enums; }
	static Ness::FSchemaBindings& GetSchemas() { return GetNessGlobals().Schemas; }
	static Ness::FCustomBindings& GetCustoms() { return GetNessGlobals().Customs; }
};

// One self-contained allocation: names, schemas, then the struct's members.
TArray64<uint8> SaveNessBlobUntyped(const void* Struct, Ness::FSplitStructId Id);

// Struct must be a constructed instance of the type that was saved. False if the blob does not validate.
bool LoadNessBlobUntyped(FMemoryView Blob, void* Struct);

// Binds a struct reflected with NESS_REFLECT_STRUCT, and the reflected structs it has as direct members, for the
// life of the process. Ness does not bind those by itself.
template <Ness::CttiReflected T>
void BindNessStructOnce()
{
	struct FMembers
	{
		FMembers()
		{
			Ness::ForEachVar<Ness::CttiOf<T>>([]<class Var>()
			{
				if constexpr (Ness::CttiReflected<typename Var::Type>)
				{
					BindNessStructOnce<typename Var::Type>();
				}
			});
		}
	};
	static FMembers Members;
	static Ness::TScopedStructBinding<T, FNessRuntime> Binding;
}

// Makes T ready to save and load. T is a reflected struct, or a type with a custom Ness binding.
template <typename T>
void BindNessTypeOnce()
{
	using CustomBinding = typename Ness::TCustomBind<T>::Type;
	if constexpr (!std::is_void_v<CustomBinding>)
	{
		// The same binding Ness makes when it meets T as a member
		Ness::BindCustomStructOnce<T, CustomBinding, FNessRuntime>();
	}
	else
	{
		BindNessStructOnce<T>();
	}
}

template <typename T>
TArray64<uint8> SaveNessBlob(const T& Value)
{
	BindNessTypeOnce<T>();
	return SaveNessBlobUntyped(&Value, Ness::GetStructId<FNessIds, T>());
}

template <typename T>
bool LoadNessBlob(FMemoryView Blob, T& OutValue)
{
	BindNessTypeOnce<T>();
	return LoadNessBlobUntyped(Blob, &OutValue);
}
