// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"

class FProperty;
class UClass;
class UStruct;

namespace Ness::UE
{

enum class EBindMode : uint8;

////////////////////////////////////////////////////////////////////////////////////////////////
// Struct binding and removal

// Binds data defined and compiled-in structs, first dropping any other struct holding their name's id
void			BindNewStructs(TConstArrayView<const UStruct*> NewStructs, TArray<const UStruct*>& OutBoundStructs);
void			BindStructDefaults(FBindId Id, const UStruct* Struct);
// Drops what Struct is bound as, looked up by pointer rather than by its current name. No-op if it isn't bound
void			DropStruct(const UStruct* Struct);

////////////////////////////////////////////////////////////////////////////////////////////////
// Flush operations

void			SchemaBindPendingDataDefinedTypes(bool bBindDefaults = true);
void			DispatchDefaultBinds();

////////////////////////////////////////////////////////////////////////////////////////////////
// Policy queries and configuration

bool			ShouldBind(const FProperty* Property);
// Nearest class in InClass's super chain (self included) with bindable content, or null when the whole chain is empty
const UClass*	FindEffectiveClass(const UClass* InClass);
void			SetPropertyBindMode(EBindMode Mode);

} // namespace Ness::UE
