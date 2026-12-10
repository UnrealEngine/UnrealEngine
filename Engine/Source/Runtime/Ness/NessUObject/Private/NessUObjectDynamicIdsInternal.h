// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBind.h"

class UEnum;
class UStruct;

namespace Ness::UE
{

struct FIndexedStruct;

// Register and drop the ids of runtime typed enums and structs in the global dynamic ids,
// which everyone else resolves through IDynamicIds on FBindContext

void			AddDynamicEnum(const UEnum* Enum, FEnumId Id);
FOptionalEnumId	FindDynamicEnum(const UEnum* Enum);
// The enum Id is registered for, which may be another enum than the one currently named after Id
const UEnum*	FindDynamicEnumOwner(FEnumId Id);
void			AddDynamicStruct(const UStruct* Struct, FBindId Id);
FOptionalBindId	FindDynamicStruct(const UStruct* Struct);
// The struct Id is registered for, which may be another struct than the one currently named after Id
const UStruct*	FindDynamicStructOwner(FBindId Id);
void			DropDynamicTypes(TConstArrayView<const UStruct*> Structs, TConstArrayView<const UEnum*> Enums, TArray<FIndexedStruct>& OutStructs, TArray<FEnumId>& OutEnums);

// The global dynamic ids, exists only to be wrapped as the inner of internal IDynamicIds sub classes
const IDynamicIds& GetUEDynamicIds();

} // namespace Ness::UE
