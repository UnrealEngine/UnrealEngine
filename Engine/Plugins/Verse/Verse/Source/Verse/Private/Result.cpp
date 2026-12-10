// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Result.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseValue.h"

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