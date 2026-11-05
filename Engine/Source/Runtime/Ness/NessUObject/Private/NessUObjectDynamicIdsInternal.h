// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBind.h"

class UEnum;
class UStruct;

namespace Ness::UE
{

// Register and drop the ids of runtime typed enums and structs in the global dynamic ids,
// which everyone else resolves through IDynamicIds on FBindContext

void			AddDynamicEnum(const UEnum* Enum, FEnumId Id);
FOptionalEnumId	DropDynamicEnum(const UEnum* Enum);
FOptionalEnumId	FindDynamicEnum(const UEnum* Enum);
// The enum Id is registered for, which may be another enum than the one currently named after Id
const UEnum*	FindDynamicEnumOwner(FEnumId Id);
void			AddDynamicStruct(const UStruct* Struct, FBindId Id);
FOptionalBindId	DropDynamicStruct(const UStruct* Struct);
FOptionalBindId	FindDynamicStruct(const UStruct* Struct);
// The struct Id is registered for, which may be another struct than the one currently named after Id
const UStruct*	FindDynamicStructOwner(FBindId Id);

// The global dynamic ids, exists only to be wrapped as the inner of internal IDynamicIds sub classes
const IDynamicIds& GetUEDynamicIds();

} // namespace Ness::UE
