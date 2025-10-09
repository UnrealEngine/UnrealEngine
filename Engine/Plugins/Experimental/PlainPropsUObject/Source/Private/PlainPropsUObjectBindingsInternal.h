// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlainPropsUObject, Log, All);

class UStruct;

namespace PlainProps::UE
{

FType			IndexStruct(const UStruct* Struct);
void			BindStruct(FBindId Id, const UStruct* Struct); // to bind dynamic structs as they are being loaded
bool			ShouldBind(const UStruct* Struct);
const UStruct*	SkipEmptyBases(const UStruct* Struct);

} // namespace PlainProps::UE

