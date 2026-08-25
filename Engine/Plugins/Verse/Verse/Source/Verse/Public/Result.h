// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseInteropUtils.h"

// IWYU pragma: begin_exports
#include "Verse.result.gen.h"
#include "Verse.success_result.gen.h"
#include "Verse.error_result.gen.h"
// IWYU pragma: end_exports

#define UE_API VERSE_API

namespace verse
{
class success_result : public UObject
{
	SUCCESS_RESULT_BODY()
private:
	TVal<FVerseValue> Success{FVerseValue::EConstruct::UninitializedValue};
public:
	UE_API static TNonNullPtr<success_result> New(FVerseValue Success);
};

class error_result : public UObject
{
	ERROR_RESULT_BODY()
private:
	TVal<FVerseValue> Error{FVerseValue::EConstruct::UninitializedValue};
public:
	UE_API static TNonNullPtr<error_result> New(FVerseValue Error);
};
}

#undef UE_API