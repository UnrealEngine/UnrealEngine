// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlainPropsUObject, Log, All);

class UField;
class UStruct;

namespace PlainProps::UE
{

FType			IndexType(const UField* Field);
bool			ShouldBind(const UStruct* Struct);
const UStruct*	SkipEmptyBases(const UStruct* In);

} // namespace PlainProps::UE

