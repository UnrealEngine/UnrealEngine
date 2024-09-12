// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMUECodeGen.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseStruct.h"

namespace Verse::CodeGen::Private
{
void ConstructUVerseStruct(UScriptStruct*& OutStruct, const UECodeGen_Private::FStructParams& Params)
{
	UObject* (*OuterFunc)() = Params.OuterFunc;
	UScriptStruct* (*SuperFunc)() = Params.SuperFunc;
	UScriptStruct::ICppStructOps* (*StructOpsFunc)() = (UScriptStruct::ICppStructOps * (*)()) Params.StructOpsFunc;

	UObject* Outer = OuterFunc ? OuterFunc() : nullptr;
	UScriptStruct* Super = SuperFunc ? SuperFunc() : nullptr;
	UScriptStruct::ICppStructOps* StructOps = StructOpsFunc ? StructOpsFunc() : nullptr;

	if (OutStruct)
	{
		return;
	}

	UVerseStruct* NewStruct = new (EC_InternalUseOnlyConstructor, Outer, UTF8_TO_TCHAR(Params.NameUTF8), Params.ObjectFlags) UVerseStruct(FObjectInitializer(), Super, StructOps, (EStructFlags)Params.StructFlags, Params.SizeOf, Params.AlignOf);
	OutStruct = NewStruct;

	FinalizeConstructedUScriptStruct(NewStruct, Params);
}
} // namespace Verse::CodeGen::Private