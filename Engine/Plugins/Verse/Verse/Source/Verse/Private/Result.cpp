// Copyright Epic Games, Inc. All Rights Reserved.

#include "Result.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseValue.h"

#include "Verse.success_result.gen.ipp"
#include "Verse.error_result.gen.ipp"

namespace verse
{
TNonNullPtr<success_result> success_result::New(FVerseValue Success)
{
	success_result* Result = NewObject<success_result>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());
	Result->Success.Init(MoveTemp(Success), Result);
	return Result;
}

TNonNullPtr<error_result> error_result::New(FVerseValue Error)
{
	error_result* Result = NewObject<error_result>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());
	Result->Error.Init(MoveTemp(Error), Result);
	return Result;
}
}