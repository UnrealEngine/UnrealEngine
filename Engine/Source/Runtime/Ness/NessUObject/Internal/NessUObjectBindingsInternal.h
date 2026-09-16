// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "Logging/LogMacros.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"

namespace UE::Ness { enum class EMemberPresence : uint8; }
namespace UE::Ness { struct FStructDeclaration; }
namespace UE::Ness { struct FStructSchemaHandle; }

#define UE_API NESSUOBJECT_API

DECLARE_LOG_CATEGORY_EXTERN(LogNessUObject, Log, All);

class FField;
class FProperty;
class UField;
class UStruct;
namespace UE::Ness { struct FSaveContext; struct ILeafRangeBinding; };

namespace UE::Ness
{

struct FSchemaBinding;

template<uint64 Mask>
static bool HasAny(uint64 Flags)
{
	return (Mask & Flags) != 0;
}

// Property CASTCLASS groupings shared by the per-property dispatch (NessBindProperty.cpp) and the
// binding-kind files that need to recognize their own inner leaf types (NessBindArray.cpp, NessBindString.cpp).
static constexpr uint64 LeafMask =			CASTCLASS_FNumericProperty | CASTCLASS_FEnumProperty| CASTCLASS_FBoolProperty;
static constexpr uint64 IntSMask =			CASTCLASS_FInt8Property | CASTCLASS_FInt16Property | CASTCLASS_FIntProperty | CASTCLASS_FInt64Property;
static constexpr uint64 IntUMask =			CASTCLASS_FByteProperty | CASTCLASS_FUInt16Property | CASTCLASS_FUInt32Property | CASTCLASS_FUInt64Property;
static constexpr uint64 ContainerMask =		CASTCLASS_FArrayProperty | CASTCLASS_FSetProperty | CASTCLASS_FMapProperty  | CASTCLASS_FOptionalProperty;
static constexpr uint64 StringMask =		CASTCLASS_FStrProperty | CASTCLASS_FUtf8StrProperty | CASTCLASS_FAnsiStrProperty | CASTCLASS_FVerseStringProperty;
static constexpr uint64 CommonStructMask =	CASTCLASS_FNameProperty | CASTCLASS_FTextProperty |  CASTCLASS_FFieldPathProperty | CASTCLASS_FClassProperty |
											CASTCLASS_FObjectProperty | CASTCLASS_FWeakObjectProperty | CASTCLASS_FSoftObjectProperty | CASTCLASS_FLazyObjectProperty |
											CASTCLASS_FDelegateProperty | CASTCLASS_FMulticastInlineDelegateProperty;
static constexpr uint64 MiscMask =			CASTCLASS_FMulticastSparseDelegateProperty | CASTCLASS_FInterfaceProperty;

UE_API void		BindStruct(FBindId Id, const UStruct* Struct); // Bind both Schema & Defaults
UE_API FType 	IndexType(const UField* Field);

void			SchemaBindPendingDataDefinedTypes(bool bBindDefaults = true);
void			DispatchDefaultBinds();
// Nearest class in InClass's super chain (self included) with bindable content, or null when the whole chain is empty
const UClass*	FindEffectiveClass(const UClass* InClass);
// Nearest struct in InStruct's super chain (self included) with bindable content, or InStruct itself when the whole chain is empty
const UScriptStruct*	GetEffectiveStruct(const UScriptStruct* InStruct);

bool			IsTypeNative(FType Type);
bool			IsStaticArrayType(FType Type);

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

inline ELeafWidth WidthOfEnum(const UEnum* Enum)
{
	using UnderlyingType = std::underlying_type_t<UEnum::EUnderlyingType>;
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::int8)   == 0);
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::int64)  == 3);
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::uint8)  == 4);
	static_assert(static_cast<UnderlyingType>(UEnum::EUnderlyingType::uint64) == 7);

	using enum ELeafWidth;
	static constexpr ELeafWidth Widths[8] = { B8, B16, B32, B64, B8, B16, B32, B64 };
	UnderlyingType Value = static_cast<UnderlyingType>(Enum->GetUnderlyingType());
	check(0 <= Value && Value < 8);
	return Widths[Value];
}

bool			ShouldBind(const FProperty* Property);

TSet<FBindId>	BindStructMembers(FBindId Id, EMemberPresence Occupancy, FOptionalDeclId SuperId, TConstArrayView<const UStruct*> StructsToWalk);

void			UnbindMembers(const FSchemaBinding& Schema, const FStructDeclaration& Decl, const UStruct* Struct);

UE_INTERNAL UE_API const ILeafRangeBinding& GetVerseStringLeafBinding();

} // namespace UE::Ness

#undef UE_API
