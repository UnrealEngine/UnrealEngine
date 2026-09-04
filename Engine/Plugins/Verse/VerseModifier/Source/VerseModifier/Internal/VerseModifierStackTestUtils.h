// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"

#if WITH_DEV_AUTOMATION_TESTS

struct FVerseRational;

namespace verse
{
class cancelable;
class modifier;
class modifier_stack;
}

namespace verse
{

struct FModifierStackTestUtils
{

// Add a modifier to a modifier_stack
VERSEMODIFIER_API static TInterfaceInstance<cancelable> AddModifier(TNonNullPtr<modifier_stack> InStack, TInterfaceInstance<modifier> InModifier, FVerseRational InPosition);

// Remove a modifier from a modifier_stack via its cancelable token
VERSEMODIFIER_API static void CancelModifier(TInterfaceInstance<cancelable> InCancelable);

};

}

#endif