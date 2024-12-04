// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMUECodeGen.h"
#include "UObject/UObjectConstructInternal.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseStruct.h"

namespace Verse::CodeGen::Private
{
void ConstructUVerseEnum(UEnum*& OutEnum, const UECodeGen_Private::FEnumParams& Params)
{
	UECodeGen_Private::ConstructUEnumHelper<UVerseEnum>(OutEnum, Params);
}

void ConstructUVerseStruct(UScriptStruct*& OutStruct, const UECodeGen_Private::FStructParams& Params)
{
	UECodeGen_Private::ConstructUScriptStructHelper<UVerseStruct>(OutStruct, Params);
}

} // namespace Verse::CodeGen::Private