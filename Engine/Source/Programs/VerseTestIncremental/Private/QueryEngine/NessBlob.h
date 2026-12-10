// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "NessBind.h"
#include "NessBindCpp.h"
#include "NessBindMember.h"
#include "NessBindUECore.h"
#include "NessCtti.h"
#include "NessDeclare.h"
#include "NessIndex.h"
#include "NessRegister.h"
#include "QueryEngine/NessCoreBindings.h"
#include "NessTypes.h"
#include "Templates/UnrealTemplate.h"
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
	static Ness::FStaticRegistrations& GetStaticRegistrations();
};

// Binds the custom bindings that registered themselves during static init. Call once, before the first save or load.
void BindRegisteredNessTypes();

// Registers a hand-written custom binding of BINDING::Type, which must be named with Ness::TTypename.
// Use at namespace scope in a .cpp file.
#define NESS_BLOB_BIND_CUSTOM_STRUCT(BINDING) \
	static Ness::TResidentStructRegistration<Ness::TCustomBinding<BINDING::Type, BINDING>, FNessRuntime, &Ness::BindNamedCustomStruct<BINDING, FNessRuntime>> UE_JOIN(GNessCustomStruct, __COUNTER__)

// The struct's members. The blob does not say what it holds: it loads only as the type it was saved as, with the
// schema that type had then. See HashNessSchema.
TArray64<uint8> SaveNessBlobUntyped(const void* Struct, Ness::FSplitStructId Id);

// Struct must be a constructed instance of the type that was saved. The blob is not validated, so always true.
bool LoadNessBlobUntyped(FMemoryView Blob, void* Struct, Ness::FSplitStructId Id);

template <Ness::CttiReflected T>
void BindNessStructOnce();

// Binds what a member of a reflected struct needs: the member's type if it is a reflected struct or has a custom
// binding named by Ness::TCustomBind, or the element type if the member is a container of them.
template <typename TMember>
struct TBindNessMember
{
	static void Bind()
	{
		if constexpr (Ness::CttiReflected<TMember>)
		{
			BindNessStructOnce<TMember>();
		}
		else if constexpr (!std::is_void_v<typename Ness::TCustomBind<TMember>::Type>)
		{
			Ness::BindCustomStructOnce<TMember, typename Ness::TCustomBind<TMember>::Type, FNessRuntime>();
		}
	}
};

// An enum reflected with NESS_REFLECT_ENUM is declared, as one value per enumerator.
template <typename TMember>
	requires std::is_enum_v<TMember>
struct TBindNessMember<TMember>
{
	static void Bind()
	{
		static Ness::TScopedEnumDeclaration<TMember, Ness::EEnumMode::Flat, FNessRuntime> Declaration;
	}
};

template <typename TElement, typename TAllocator>
struct TBindNessMember<TArray<TElement, TAllocator>>
{
	static void Bind() { TBindNessMember<TElement>::Bind(); }
};

// Binds a struct reflected with NESS_REFLECT_STRUCT, and the reflected structs it has as members or in TArray
// members, for the life of the process. Ness does not bind those by itself.
template <Ness::CttiReflected T>
void BindNessStructOnce()
{
	struct FMembers
	{
		FMembers()
		{
			Ness::ForEachVar<Ness::CttiOf<T>>([]<class Var>()
			{
				TBindNessMember<typename Var::Type>::Bind();
			});
		}
	};
	static FMembers Members;
	static Ness::TScopedStructBinding<T, FNessRuntime> Binding;
}

// Makes T ready to save and load. T is a reflected struct, or a type whose custom binding is registered.
template <typename T>
void BindNessTypeOnce()
{
	TBindNessMember<T>::Bind();
}

// Hash of what a blob of the struct is written against: the schemas of the struct and of every struct and enum it
// reaches through its members, as Ness saves them, the names they use as text, and the version each struct declares.
// A blob loads only while its type has the hash it was saved with.
FIoHash HashNessSchemaUntyped(Ness::FSplitStructId Id);

FString GetNessTypeNameUntyped(Ness::FDeclId Id);

template <typename T>
FIoHash HashNessSchema()
{
	BindNessTypeOnce<T>();
	return HashNessSchemaUntyped(Ness::GetStructId<FNessIds, T>());
}

template <typename T>
FString GetNessTypeName()
{
	const Ness::FSplitStructId Id = Ness::GetStructId<FNessIds, T>();
	return GetNessTypeNameUntyped(Id.DeclId);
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
	return LoadNessBlobUntyped(Blob, &OutValue, Ness::GetStructId<FNessIds, T>());
}
