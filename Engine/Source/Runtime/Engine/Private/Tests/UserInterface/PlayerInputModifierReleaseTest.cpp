// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputCoreTypes.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

// Tests covering the chorded-binding release semantics behind UE-95356: legacy action/key bindings with a modifier
// (Shift/Ctrl/Alt/Cmd) dropped their IE_Released event if the modifier was released before the primary key, because
// the release was gated on the live modifier state. The fix gates releases on the modifier state captured when the
// key's press was processed (FKeyState::b*PressedAtLastPressEvent), so releases are dispatched to exactly the
// chords whose press was dispatched. That also covers the interaction between bare and chorded mappings on the
// same key, where a release passing the wrong chord's gate would be discarded or stolen through chord masking.
//
// The related Windows numpad-under-Shift virtual-key remap (UE-134277) is fixed in
// FWindowsApplication::ProcessDeferredMessage, which requires a live HWND and Windows message pump and so cannot be
// driven from a headless automation test. Its fix is verified by inspection; see the changelist summary.

namespace UE::PlayerInputModifierReleaseTest::Private
{
	static const FName ChordedActionName(TEXT("TestChordedAction"));
	static const FName BareActionName(TEXT("TestBareAction"));

	/** Counts the IE_Pressed and IE_Released dispatches the test observes. */
	struct FActionCounter
	{
		int32 PressedCount = 0;
		int32 ReleasedCount = 0;
	};

	/**
	 * Spawns a PlayerController owning a fresh UPlayerInput and UInputComponent. The PlayerInput is outered to the
	 * PlayerController so UPlayerInput::GetWorld() resolves the test world.
	 */
	static APlayerController* CreatePlayerInputAndComponent(UWorld* World, UPlayerInput*& OutPlayerInput, UInputComponent*& OutInputComponent)
	{
		APlayerController* PlayerController = World->SpawnActor<APlayerController>();
		if (!PlayerController)
		{
			return nullptr;
		}

		OutPlayerInput = NewObject<UPlayerInput>(PlayerController);
		OutInputComponent = NewObject<UInputComponent>(PlayerController);
		return PlayerController;
	}

	/**
	 * Binds both IE_Pressed and IE_Released for the given action (making it a paired action) to delegates that
	 * increment Counter. Lambda delegates are used because the legacy BindAction helpers require a UObject target
	 * and a plain counter struct is sufficient here.
	 */
	static void BindPairedAction(UInputComponent* InputComponent, const FName ActionName, FActionCounter& Counter)
	{
		FActionCounter* CounterPtr = &Counter;

		FInputActionBinding PressedBinding(ActionName, IE_Pressed);
		PressedBinding.ActionDelegate.GetDelegateForManualSet().BindLambda([CounterPtr]() { ++CounterPtr->PressedCount; });
		InputComponent->AddActionBinding(MoveTemp(PressedBinding));

		FInputActionBinding ReleasedBinding(ActionName, IE_Released);
		ReleasedBinding.ActionDelegate.GetDelegateForManualSet().BindLambda([CounterPtr]() { ++CounterPtr->ReleasedCount; });
		InputComponent->AddActionBinding(MoveTemp(ReleasedBinding));
	}

	/** Maps ChordedActionName to Shift+G on the given PlayerInput and binds it as a paired action. */
	static void SetupChordedAction(UPlayerInput* PlayerInput, UInputComponent* InputComponent, FActionCounter& Counter)
	{
		PlayerInput->AddActionMapping(FInputActionKeyMapping(ChordedActionName, EKeys::G, /*bShift=*/true, /*bCtrl=*/false, /*bAlt=*/false, /*bCmd=*/false));
		BindPairedAction(InputComponent, ChordedActionName, Counter);
	}

	static FKey GetCtrlChordKey()
	{
#if PLATFORM_MAC
		return EKeys::LeftCommand;
#else
		return EKeys::LeftControl;
#endif
	}

	/** Maps BareActionName to G (no modifiers) on the given PlayerInput and binds it as a paired action. */
	static void SetupBareAction(UPlayerInput* PlayerInput, UInputComponent* InputComponent, FActionCounter& Counter)
	{
		PlayerInput->AddActionMapping(FInputActionKeyMapping(BareActionName, EKeys::G, /*bShift=*/false, /*bCtrl=*/false, /*bAlt=*/false, /*bCmd=*/false));
		BindPairedAction(InputComponent, BareActionName, Counter);
	}
}

/**
 * UE-95356: An action bound with a modifier (Shift+G) must still fire its IE_Released delegate when the primary
 * key is released, even if the modifier (Shift) was released first - whether the two releases arrive on separate
 * frames or within the same frame.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordModifierReleasedFirstFiresReleaseTest,
	"System.Engine.Input.LegacyChord.ModifierReleasedFirstStillFiresRelease",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordModifierReleasedFirstFiresReleaseTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	// Ensure the fix is enabled for this test regardless of any project override; restored on scope exit.
	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter Counter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}
	SetupChordedAction(PlayerInput, InputComponent, Counter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	// Frame 1: press Shift, then press G. Expect the Pressed delegate to fire.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Pressed should fire once after Shift+G pressed"), Counter.PressedCount, 1);
	TestEqual(TEXT("Released should not have fired yet"), Counter.ReleasedCount, 0);

	// Frame 2: release Shift on its own frame. Nothing should fire, and the pending G release must survive.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Releasing the modifier alone should not fire the action's release"), Counter.ReleasedCount, 0);

	// Frame 3: release G. This is the bug repro: the modifier is gone by the time the G release is evaluated.
	// With the fix, the Released delegate must still fire because Shift was held when G was pressed.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Released must fire even though the modifier was released before the key (UE-95356)"), Counter.ReleasedCount, 1);
	TestEqual(TEXT("Pressed should not fire again"), Counter.PressedCount, 1);

	// Second cycle: both releases arriving within the same frame (modifier release processed first) must also fire.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Pressed should fire for the second cycle"), Counter.PressedCount, 2);

	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Released must fire when modifier and key are released in the same frame"), Counter.ReleasedCount, 2);

	return true;
}

/**
 * UE-95356 (opt-out path): with the fix disabled the legacy behavior is restored, i.e. the release is dropped if
 * the modifier is released first. This documents the CVar contract and guards against the fix leaking into the
 * legacy code path.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordLegacyDropsReleaseWhenDisabledTest,
	"System.Engine.Input.LegacyChord.ModifierReleaseDroppedWhenDisabled",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordLegacyDropsReleaseWhenDisabledTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("0"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter Counter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}
	SetupChordedAction(PlayerInput, InputComponent, Counter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Pressed should fire once"), Counter.PressedCount, 1);

	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	// Legacy behavior: the release is dropped because the live modifier gate failed on the release frame.
	TestEqual(TEXT("Legacy path drops the release when the modifier is released first"), Counter.ReleasedCount, 0);

	return true;
}

/**
 * Control case: when the modifier is held through the release (the "happy path"), the release fires exactly once.
 * This guards against a regression where the press-time gate would suppress or duplicate a normal release.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordModifierHeldThroughReleaseTest,
	"System.Engine.Input.LegacyChord.ModifierHeldThroughReleaseFiresRelease",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordModifierHeldThroughReleaseTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter Counter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}
	SetupChordedAction(PlayerInput, InputComponent, Counter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	// Release G while Shift is still held.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Pressed fires once"), Counter.PressedCount, 1);
	TestEqual(TEXT("Released fires exactly once when the modifier is held through the release"), Counter.ReleasedCount, 1);

	return true;
}

/**
 * With G and Shift+G mapped to two different actions, a bare G press/release (no modifier involved at any point)
 * must fire exactly the bare action's pressed and released delegates. The chorded action must stay silent: if its
 * release were allowed through the modifier gate it would mask the bare mapping's release (FInputChord masking
 * discards the less-specific chord), dropping the bare release and firing the chorded one spuriously.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordBareAndChordedSiblingsTest,
	"System.Engine.Input.LegacyChord.BareAndChordedSiblingsStayBalanced",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordBareAndChordedSiblingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter BareCounter;
	FActionCounter ChordedCounter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}
	SetupBareAction(PlayerInput, InputComponent, BareCounter);
	SetupChordedAction(PlayerInput, InputComponent, ChordedCounter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	// Frame 1: press G with no modifier.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Bare action pressed fires"), BareCounter.PressedCount, 1);
	TestEqual(TEXT("Chorded action pressed must not fire without the modifier"), ChordedCounter.PressedCount, 0);

	// Frame 2: release G.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Bare action released fires (not masked by the chorded sibling)"), BareCounter.ReleasedCount, 1);
	TestEqual(TEXT("Chorded action released must not fire - its press never fired"), ChordedCounter.ReleasedCount, 0);

	return true;
}

/**
 * With G and Shift+G mapped to two different actions, a Shift+G press followed by a modifier-first release must
 * fire exactly the chorded action's pressed and released delegates; the bare action's press was masked by the more
 * specific chord and its release must be masked the same way.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordChordedSiblingModifierFirstReleaseTest,
	"System.Engine.Input.LegacyChord.ChordedSiblingModifierFirstRelease",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordChordedSiblingModifierFirstReleaseTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter BareCounter;
	FActionCounter ChordedCounter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}
	SetupBareAction(PlayerInput, InputComponent, BareCounter);
	SetupChordedAction(PlayerInput, InputComponent, ChordedCounter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	// Frame 1: press Shift+G. The chorded action masks the bare one.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Chorded action pressed fires"), ChordedCounter.PressedCount, 1);
	TestEqual(TEXT("Bare action pressed is masked by the chord"), BareCounter.PressedCount, 0);

	// Frame 2: release Shift first.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	// Frame 3: release G. The chorded release must fire (press-time modifier state) and mask the bare release.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Chorded action released fires exactly once (UE-95356)"), ChordedCounter.ReleasedCount, 1);
	TestEqual(TEXT("Bare action released stays masked - its press never fired"), BareCounter.ReleasedCount, 0);

	return true;
}

/**
 * Pressing the modifier while the bare key is already held must not let the chorded sibling steal the bare
 * mapping's release: the release belongs to the chord state that was active at press time, not at release time.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordModifierPressedMidHoldTest,
	"System.Engine.Input.LegacyChord.ModifierPressedMidHoldDoesNotStealRelease",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordModifierPressedMidHoldTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter BareCounter;
	FActionCounter ChordedCounter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}
	SetupBareAction(PlayerInput, InputComponent, BareCounter);
	SetupChordedAction(PlayerInput, InputComponent, ChordedCounter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	// Frame 1: press G with no modifier - the bare action's press fires.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Bare action pressed fires"), BareCounter.PressedCount, 1);

	// Frame 2: press Shift while G is held. No G press event occurs, so nothing new fires.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Chorded action pressed must not fire from the modifier alone"), ChordedCounter.PressedCount, 0);

	// Frame 3: release G while Shift is still held. The release belongs to the bare action whose press fired;
	// the chorded sibling passed the live modifier test here before the fix and masked the bare release away.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Bare action released fires despite the modifier being held now"), BareCounter.ReleasedCount, 1);
	TestEqual(TEXT("Chorded action must not fire a release - its press never fired"), ChordedCounter.ReleasedCount, 0);
	TestEqual(TEXT("Chorded action still has no press"), ChordedCounter.PressedCount, 0);

	return true;
}

/**
 * UE-95356 for FInputKeyBinding (BindKey) chords: a Shift+G key binding must fire its IE_Released delegate when G
 * is released after Shift, covering the UPlayerInput::GetChordForKey code path.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputKeyBindingChordReleasedFirstTest,
	"System.Engine.Input.LegacyChord.KeyBindingModifierReleasedFirstStillFiresRelease",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputKeyBindingChordReleasedFirstTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter Counter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}

	const FInputChord ShiftG(EKeys::G, /*bInShift=*/true, /*bInCtrl=*/false, /*bInAlt=*/false, /*bInCmd=*/false);
	FActionCounter* CounterPtr = &Counter;

	FInputKeyBinding PressedBinding(ShiftG, IE_Pressed);
	PressedBinding.KeyDelegate.GetDelegateForManualSet().BindLambda([CounterPtr]() { ++CounterPtr->PressedCount; });
	InputComponent->KeyBindings.Emplace(MoveTemp(PressedBinding));

	FInputKeyBinding ReleasedBinding(ShiftG, IE_Released);
	ReleasedBinding.KeyDelegate.GetDelegateForManualSet().BindLambda([CounterPtr]() { ++CounterPtr->ReleasedCount; });
	InputComponent->KeyBindings.Emplace(MoveTemp(ReleasedBinding));

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Key binding pressed fires"), Counter.PressedCount, 1);

	// Release Shift first, then G on a later frame.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Key binding released fires even though the modifier was released first (UE-95356)"), Counter.ReleasedCount, 1);
	TestEqual(TEXT("Key binding pressed does not fire again"), Counter.PressedCount, 1);

	return true;
}

/**
 * UE-95356 regression: a same-update collision between a pending release from an OLDER press and a fresh
 * re-press of the same physical key must not corrupt the modifier snapshot the pending release needs. Shift+G
 * is pressed (fires), then in a single update - before ProcessInputStack evaluates the batch - G is released
 * while Shift is still held, Shift is released, and G is re-pressed. The pending release must still see Shift
 * held (the snapshot from the original press, not the live state after this update), the re-press's own
 * snapshot must end up reflecting its own (unmodified) context rather than inheriting the stale one, and the
 * action's paired-chord capture (FActionKeyDetails::CapturingChord) must clear rather than stay stuck on the
 * older chord. CapturingChord is private, so it is observed indirectly through a same-action Ctrl+G mapping:
 * Ctrl+G and Shift+G have disjoint modifiers and so never mask each other, meaning the only thing that could
 * block Ctrl+G from firing afterward is a stale CapturingChord left over from the Shift+G cycle.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerInputChordSameUpdateReleaseAndRepressCollisionTest,
	"System.Engine.Input.LegacyChord.SameUpdateReleaseAndRepressCollision",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerInputChordSameUpdateReleaseAndRepressCollisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::PlayerInputModifierReleaseTest::Private;

	TSharedPtr<FScopedTestEnvironment> TestEnvironment = FScopedTestEnvironment::Get();
	TestEnvironment->SetConsoleVariableValue(TEXT("Input.bChordReleasesUsePressTimeModifiers"), TEXT("1"));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
	{
		WorldWrapper.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	FActionCounter Counter;
	UPlayerInput* PlayerInput = nullptr;
	UInputComponent* InputComponent = nullptr;
	if (!CreatePlayerInputAndComponent(World, PlayerInput, InputComponent))
	{
		AddError(TEXT("Failed to set up the player input objects."));
		return false;
	}

	// ChordedActionName is bound to two non-masking chords on the same key: Shift+G drives the collision
	// below, and Ctrl+G is used afterward as the CapturingChord probe described above.
	PlayerInput->AddActionMapping(FInputActionKeyMapping(ChordedActionName, EKeys::G, /*bShift=*/true, /*bCtrl=*/false, /*bAlt=*/false, /*bCmd=*/false));
	PlayerInput->AddActionMapping(FInputActionKeyMapping(ChordedActionName, EKeys::G, /*bShift=*/false, /*bCtrl=*/true, /*bAlt=*/false, /*bCmd=*/false));
	BindPairedAction(InputComponent, ChordedActionName, Counter);

	TArray<UInputComponent*> InputStack;
	InputStack.Add(InputComponent);

	const float DeltaTime = 1.0f / 60.0f;

	// Frame 1: press Shift+G. Captures the press-time snapshot (Shift held) and sets CapturingChord = Shift+G.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Shift+G pressed fires"), Counter.PressedCount, 1);

	// Frame 2, one update: release G (Shift still held), release Shift, then re-press G - all accumulated
	// before this single ProcessInputStack call. This is the reviewer's repro: without preserving the
	// press-time snapshot for the pending release, the live-modifier check at evaluation time (Shift now up)
	// would drop the release exactly like the original UE-95356 bug.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("The pending release from the original Shift+G press must still fire"), Counter.ReleasedCount, 1);
	TestEqual(TEXT("The colliding re-press is unmodified (Shift is up by the time it lands) so it must not fire a press again"), Counter.PressedCount, 1);

	// Frame 3: release G alone (no collision, Shift/Ctrl both up). If the re-press's own snapshot was never
	// refreshed after the collision, it would still read Shift-held from the ORIGINAL press and spuriously
	// fire a second release here for a press that was never chorded.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Released, 0.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("The re-press's own release must not spuriously re-fire the stale Shift+G chord"), Counter.ReleasedCount, 1);

	// Frame 4: press Ctrl+G (Cmd+G on Mac). Ctrl+G and Shift+G don't mask each other (disjoint modifier sets), so this can
	// only be blocked by CapturingChord still being stuck on the Shift+G chord from the collision - which
	// requires the collision's release dispatch to have cleared it, not just fired it.
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(GetCtrlChordKey(), IE_Pressed, 1.0f));
	PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::G, IE_Pressed, 1.0f));
	PlayerInput->ProcessInputStack(InputStack, DeltaTime, /*bGamePaused=*/false);

	TestEqual(TEXT("Ctrl+G must fire - CapturingChord must have cleared after the Shift+G release, not stayed stuck on it"), Counter.PressedCount, 2);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
