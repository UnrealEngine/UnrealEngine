// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/InputChord.h"

// Tests for FInputBindingManager (Framework/Commands).

namespace UE::Slate::Test::InputBindingManager
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

// FInputBindingManager::GetCommandInfoFromInputChord dereferenced the binding context of an unknown context name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputBindingManagerUnknownContextTest, "Slate.Commands.InputBindingManager.UnknownContextHasNoCommand", UE::Slate::Test::InputBindingManager::TestFlags)
bool FSlateInputBindingManagerUnknownContextTest::RunTest(const FString& Parameters)
{
	const FInputChord Chord(EKeys::F12, EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift);
	const FName UnknownContext(TEXT("SlateInputBindingManagerTest_UnknownBindingContext"));
	TestFalse(TEXT("No command for an unknown context (active chords)"), FInputBindingManager::Get().GetCommandInfoFromInputChord(UnknownContext, Chord, false).IsValid());
	TestFalse(TEXT("No command for an unknown context (default chords)"), FInputBindingManager::Get().GetCommandInfoFromInputChord(UnknownContext, Chord, true).IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
