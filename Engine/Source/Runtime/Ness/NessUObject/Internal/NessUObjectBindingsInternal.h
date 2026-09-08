// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessSchemaTypes.h"
#include "Logging/LogMacros.h"
#include "UObject/ObjectMacros.h"

#define UE_API NESSUOBJECT_API

DECLARE_LOG_CATEGORY_EXTERN(LogNessUObject, Log, All);

class FField;
class FProperty;
class UField;
class UStruct;
namespace UE::Ness { struct FSaveContext; struct ILeafRangeBinding; };

namespace UE::Ness
{

template<uint64 Mask>
static bool HasAny(uint64 Flags)
{
	return (Mask & Flags) != 0;
}

UE_API void		BindStruct(FBindId Id, const UStruct* Struct); // Bind both Schema & Defaults
UE_API FType 	IndexType(const UField* Field);

void			SchemaBindPendingDataDefinedTypes();
// Nearest class in InClass's super chain (self included) with bindable content, or null when the whole chain is empty
const UClass*		FindEffectiveClass(const UClass* InClass);
// Nearest struct in InStruct's super chain (self included) with bindable content, or InStruct itself when the whole chain is empty
const UScriptStruct*	GetEffectiveStruct(const UScriptStruct* InStruct);

bool			IsTypeNative(FType Type);

// Helpers for native UField and FProperty meta bindings
FType			IndexMetaType(const UField* Field);
FType			IndexStructDefaultInstance(const UStruct* Struct);
bool			HasStructDefaultInstance(const UStruct* Struct);
void 			BindMetaStruct(FBindId Id, const UStruct* Struct);
void			BindMetaStruct(FBindId Id, FStructSchemaHandle Struct, TConstArrayView<FStructId> RuntimeIds);
bool			BindStructSchema(FBindId Id, const UStruct* Struct);
void			BindStructDefaults(FBindId Id, const UStruct* Struct);
void			BindStructDefaultInstance(const UStruct* Struct);
void			DropStruct(FBindId Id, const UStruct* Struct);

void			BindMetaEnum(FBindId Id, const UEnum* Enum);
void			BindMetaEnum(FBindId Id, FStructSchemaHandle Enum, TConstArrayView<FStructId> RuntimeIds);
bool			DeclareEnum(FEnumId Id, const UEnum* Enum);
void			DropEnum(FEnumId Id, const UEnum* Enum);

UE_INTERNAL UE_API const ILeafRangeBinding& GetVerseStringLeafBinding();

} // namespace UE::Ness

#undef UE_API
