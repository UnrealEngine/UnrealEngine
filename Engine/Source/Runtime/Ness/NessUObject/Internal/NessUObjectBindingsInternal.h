// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// NessUObject internals currently shared with NessEngine and VerseNess.
//
// Only meant for temporary workarounds and API exploration, not intended for shipping use.
// Everything here is expected to be replaced by a proper public API or made private.
// Module-private declarations belong in Private/NessUObjectBindings.h, not here.

#include "NessTypes.h"

#define UE_API NESSUOBJECT_API

class UField;
class UStruct;
namespace Ness { struct ILeafRangeBinding; }
namespace Ness::UE
{

UE_API void		BindStruct(FBindId Id, const UStruct* Struct); // Bind both Schema & Defaults
UE_API FType 	IndexType(const UField* Field);

UE_INTERNAL UE_API const ILeafRangeBinding& GetVerseStringLeafBinding();
UE_INTERNAL UE_API void BindUObjectModuleOnce();

} // namespace Ness::UE

#undef UE_API
