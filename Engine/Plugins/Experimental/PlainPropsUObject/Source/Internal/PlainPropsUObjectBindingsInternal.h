// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsSchemaTypes.h"
#include "Logging/LogMacros.h"
#include "UObject/ObjectMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlainPropsUObject, Log, All);

class FField;
class FProperty;
class UField;
class UStruct;
namespace PlainProps { struct FSaveContext; };

namespace PlainProps::UE
{

template<uint64 Mask>
static bool HasAny(uint64 Flags)
{
	return (Mask & Flags) != 0;
}

PLAINPROPSUOBJECT_API void	BindStruct(FBindId Id, const UStruct* Struct);
PLAINPROPSUOBJECT_API FType IndexType(const UField* Field);

bool			ShouldBind(const UStruct* Struct);
const UStruct*	SkipEmptyBases(const UStruct* Struct);

// Helpers for native UField and FProperty meta bindings
FType			IndexMetaType(const UField* Field);
FType			IndexStructDefaultInstance(const UStruct* Struct);
bool			HasStructDefaultInstance(const UStruct* Struct);
void 			BindStructMeta(FBindId Id, const UStruct* Struct);
void			BindStructMeta(FBindId Id, FStructSchemaHandle Struct, TConstArrayView<FStructId> RuntimeIds);
bool			BindStructOnly(FBindId Id, const UStruct* Struct);
void			BindStructDefaults(FBindId Id, const UStruct* Struct);
void			BindStructDefaultInstance(const UStruct* Struct);
void			DropStruct(FBindId Id, const UStruct* Struct);

void			BindEnumMeta(FBindId Id, const UEnum* Enum);
void			BindEnumMeta(FBindId Id, FStructSchemaHandle Enum, TConstArrayView<FStructId> RuntimeIds);
bool			DeclareEnum(FEnumId Id, const UEnum* Enum);
void			DropEnum(FEnumId Id, const UEnum* Enum);

} // namespace PlainProps::UE

