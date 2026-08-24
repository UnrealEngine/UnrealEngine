// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseModifierStackTestUtils.h"
#include "VerseModifierStack.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace verse
{

TInterfaceInstance<cancelable> FModifierStackTestUtils::AddModifier(TNonNullPtr<modifier_stack> InStack, TInterfaceInstance<modifier> InModifier, FVerseRational InPosition)
{
	return InStack->AddModifierInternal(InModifier, InPosition);
}

void FModifierStackTestUtils::CancelModifier(TInterfaceInstance<cancelable> InCancelable)
{
	InCancelable->Cancel(FExecutionContext::GetActiveContext());
}

}

#endif