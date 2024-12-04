// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UEnum;
class UScriptStruct;

namespace UECodeGen_Private
{
struct FEnumParams;
struct FStructParams;
} // namespace UECodeGen_Private

namespace Verse::CodeGen::Private
{
COREUOBJECT_API void ConstructUVerseEnum(UEnum*& OutEnum, const UECodeGen_Private::FEnumParams& Params);
COREUOBJECT_API void ConstructUVerseStruct(UScriptStruct*& OutStruct, const UECodeGen_Private::FStructParams& Params);
} // namespace Verse::CodeGen::Private