// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"

class FProperty;
class UClass;
class UScriptStruct;
class UStruct;

namespace Ness
{
enum class EMemberPresence : uint8;
struct FSchemaBinding;
struct FStructDeclaration;
} // namespace Ness

namespace Ness::UE
{

enum class EBindMode : uint8;

void			SchemaBindPendingDataDefinedTypes(bool bBindDefaults = true);
void			DispatchDefaultBinds();
void			SetPropertyBindMode(EBindMode Mode);
// Nearest class in InClass's super chain (self included) with bindable content, or null when the whole chain is empty
const UClass*	FindEffectiveClass(const UClass* InClass);
// Nearest struct in InStruct's super chain (self included) with bindable content, or InStruct itself when the whole chain is empty
const UScriptStruct*	GetEffectiveStruct(const UScriptStruct* InStruct);

void			BindStructDefaults(FBindId Id, const UStruct* Struct);
// Drops what Struct is bound as, looked up by pointer rather than by its current name. No-op if it isn't bound
void			DropStruct(const UStruct* Struct);
// Binds data defined and compiled-in structs, first dropping any other struct holding their name's id
void			BindNewStructs(TConstArrayView<const UStruct*> NewStructs, TArray<const UStruct*>& OutBoundStructs);

bool			ShouldBind(const FProperty* Property);
void			BindMembers(FBindId Id, EMemberPresence Occupancy, FOptionalDeclId SuperId, TConstArrayView<const UStruct*> StructsToWalk);
void			UnbindMembers(const FSchemaBinding& Schema, const FStructDeclaration& Decl, const UStruct* Struct);

} // namespace Ness::UE
