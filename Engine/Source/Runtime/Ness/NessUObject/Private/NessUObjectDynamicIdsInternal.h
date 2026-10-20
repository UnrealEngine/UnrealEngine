// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBind.h"

class UEnum;
class UStruct;

namespace UE::Ness
{

// Register and drop the ids of runtime typed enums and structs in the global dynamic ids,
// which everyone else resolves through IDynamicIds on FBindContext

void			AddDynamicEnum(const UEnum* Enum, FEnumId Id);
FEnumId			DropDynamicEnum(const UEnum* Enum);
void			AddDynamicStruct(const UStruct* Struct, FBindId Id);
FDualStructId	DropDynamicStruct(const UStruct* Struct);

// The global dynamic ids, exists only to be wrapped as the inner of internal IDynamicIds sub classes
const IDynamicIds& GetUEDynamicIds();

} // namespace UE::Ness
