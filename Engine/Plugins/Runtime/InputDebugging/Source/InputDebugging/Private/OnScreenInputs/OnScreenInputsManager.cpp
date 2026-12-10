// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnScreenInputsManager.h"

#if !UE_BUILD_SHIPPING

#include "CommonInputSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Misc/DelayedAutoRegister.h"
#include "OnScreenInputProcessor.h"
#include "OnScreenInputState.h"
#include "OnScreenInputsStyle.h"

// Forward-declared in the header; only the .cpp needs the widget's full type.
#include "SOnScreenInputsOverlay.h"

/** Name of the DebugDisplay category used by `showdebug OnScreenInputs`. */
static const FName GOnScreenInputsCategory(TEXT("OnScreenInputs"));

/** Tracks whether Get() has constructed the singleton, so Shutdown() never creates it. */
static bool GOnScreenInputsManagerConstructed = false;

// -----------------------------------------------------------------------------
// Bootstrap
//
// Constructing the manager on the first Get() is enough — its FTickableGameObject
// base registers itself with the tickable manager, and from then on Tick() runs
// once per game-thread frame. FDelayedAutoRegisterHelper just guarantees Get()
// is invoked at engine init so the manager exists before anyone types the console
// command; no engine-file edit needed.
//
// Console autocomplete for `ShowDebug OnScreenInputs` is registered via the
// plugin's Config/Input.ini ManualAutoCompleteList entry (same mechanism as the
// plugin's ShowDebug Devices / DeviceProperty entries), which both the in-game
// UConsole and the editor console executor consume.
// -----------------------------------------------------------------------------

static FDelayedAutoRegisterHelper GOnScreenInputsBootstrap(
	EDelayedRegisterRunPhase::EndOfEngineInit, UE_MODULE_NAME,
	[]()
	{
		FOnScreenInputsManager::Get();
	});

FOnScreenInputsManager& FOnScreenInputsManager::Get()
{
	static FOnScreenInputsManager Instance;
	GOnScreenInputsManagerConstructed = true;
	return Instance;
}

void FOnScreenInputsManager::Shutdown()
{
	// Never construct the singleton on the teardown path.
	if (!GOnScreenInputsManagerConstructed)
	{
		return;
	}

	FOnScreenInputsManager& Manager = Get();
	Manager.Hide();
	Manager.bIntendedVisible = false;
	Manager.bShutDown = true;
}

FOnScreenInputsManager::FOnScreenInputsManager() = default;

FOnScreenInputsManager::~FOnScreenInputsManager()
{
	UnbindInputMethodChanged();

	if (Overlay.IsValid())
	{
		Overlay->DetachState();
	}
	if (FSlateApplication::IsInitialized() && Processor.IsValid())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(Processor);
	}

	// Full Hide() is unsafe during static teardown because engine globals and
	// the viewport may already be gone. Feature-owned teardown remains safe here:
	// unbind CommonInput through its weak pointer, detach widget state before
	// State is destroyed, and unregister the processor while Slate is initialized.
	// Viewport cleanup remains in the normal user-driven Hide() path.
}

TStatId FOnScreenInputsManager::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FOnScreenInputsManager, STATGROUP_Tickables);
}

// -----------------------------------------------------------------------------
// Per-frame reconciliation
// -----------------------------------------------------------------------------

void FOnScreenInputsManager::Tick(float /*DeltaTime*/)
{
	AHUD* const CurrentHUD = FindPrimaryHUD();

	// -----------------------------------------------------------------------
	// Detect HUD identity change (map load, respawn, seamless travel).
	// The prior HUD's DebugDisplay was destroyed with it; if the user had the
	// overlay on, propagate that intent into the fresh HUD's DebugDisplay so
	// its ShouldDisplayDebug agrees with what we're about to draw.
	// -----------------------------------------------------------------------
	AHUD* const PreviousHUD = LastSeenHUD.Get();
	if (CurrentHUD != nullptr && CurrentHUD != PreviousHUD)
	{
		UnbindInputMethodChanged();
		BindInputMethodChanged();
		LastSeenHUD = CurrentHUD;

		if (bIntendedVisible && !CurrentHUD->ShouldDisplayDebug(GOnScreenInputsCategory))
		{
			// Set the HUD state directly rather than calling ShowDebug(), which
			// TOGGLES a named category: in the (bShowDebugInfo == false, category
			// still in DebugDisplay) state — reachable via a bare `showdebug`
			// toggle-off — ShowDebug() would REMOVE the category instead of
			// restoring it. AddUnique + the flag is idempotent in every state.
			CurrentHUD->DebugDisplay.AddUnique(GOnScreenInputsCategory);
			CurrentHUD->bShowDebugInfo = true;
		}
	}

	if (CurrentHUD == nullptr)
	{
		++NumTicksWithoutHUD;
		if (NumTicksWithoutHUD >= 120 && Overlay.IsValid())
		{
			Hide();
		}
	}
	else
	{
		NumTicksWithoutHUD = 0;
	}

	// -----------------------------------------------------------------------
	// Decide what to show.  When a HUD exists, its DebugDisplay is the source
	// of truth — this is what makes a user-issued `showdebug OnScreenInputs`
	// still turn the overlay OFF.  During a brief transition gap where no HUD
	// is present, we preserve the last intent so we don't tear-down/rebuild.
	// -----------------------------------------------------------------------
	const bool bWantShown = (CurrentHUD != nullptr)
		? CurrentHUD->ShouldDisplayDebug(GOnScreenInputsCategory)
		: bIntendedVisible && NumTicksWithoutHUD < 120;

	if (CurrentHUD != nullptr)
	{
		bIntendedVisible = bWantShown;
	}

	const bool bIsShown = Overlay.IsValid();
	if (bWantShown && !bIsShown)
	{
		Show();
	}
	else if (!bWantShown && bIsShown)
	{
		Hide();
	}

	// Always prune while the overlay is up — this is what makes the trail fade
	// AND the keyboard linger expire even during frames with no new input.
	// Cheap: one scan per stick + one scan of the release map.
	if (State.IsValid())
	{
		PruneTrails();
		PruneKeyboardLinger();
	}
}

AHUD* FOnScreenInputsManager::FindPrimaryHUD() const
{
	if (!GEngine)
	{
		return nullptr;
	}

	// Walk live world contexts and return the FIRST game/PIE world's primary
	// HUD.  Split-screen counts as one world with one primary HUD; the overlay
	// is a single UI regardless.
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType != EWorldType::Game && Context.WorldType != EWorldType::PIE)
		{
			continue;
		}

		UWorld* World = Context.World();
		if (!World)
		{
			continue;
		}

		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (AHUD* HUD = PC->GetHUD())
			{
				return HUD;
			}
		}
	}

	return nullptr;
}

// -----------------------------------------------------------------------------
// Rising / falling edges
// -----------------------------------------------------------------------------

void FOnScreenInputsManager::Show()
{
	// Slate must exist before we can register a preprocessor or add a widget.
	if (!FSlateApplication::IsInitialized() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}

	// Fresh state every time so a previous session's PressedKeys / trails don't
	// leak in — feels bad if you release a key while the overlay was hidden
	// and it appears to still be down when you re-enable it.
	State = MakeUnique<FOnScreenInputState>();

	BindInputMethodChanged();

	// The manager registers the processor with Slate in the earliest (Overlay)
	// priority bucket. Every Handle* override returns false, so nothing downstream is
	// affected — the processor is a pure observer.
	Processor = MakeShared<FOnScreenInputProcessor>(*State);
	// Use the plain enum overload — the FInputPreprocessorRegistrationKey struct
	// has GENERATED_BODY() with no user-declared ctor, so aggregate initialization
	// is not guaranteed to compile cleanly.  Priority defaults to INDEX_NONE
	// (append to bucket) here, which is what we want.
	FSlateApplication::Get().RegisterInputPreProcessor(Processor, EInputPreProcessorType::Overlay);

	// Build the overlay widget on top of the state.
	Overlay = SNew(SOnScreenInputsOverlay).State(State.Get());

	// Wrap in an outer SOverlay so the overlay pins itself to the configured
	// viewport corner regardless of viewport size, then attach with a high Z
	// order so it draws over gameplay UI.  Save the wrapper —
	// RemoveViewportWidgetContent needs the exact same TSharedRef we handed in.
	//
	// Uniform padding works for every anchor: only the slot's HAlign/VAlign
	// changes to pick which corner is hugged.
	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();

	EHorizontalAlignment HAlign = HAlign_Right;
	EVerticalAlignment   VAlign = VAlign_Bottom;
	switch (Style.Anchor)
	{
	case EOnScreenInputsCorner::TopLeft:     HAlign = HAlign_Left;  VAlign = VAlign_Top;    break;
	case EOnScreenInputsCorner::TopRight:    HAlign = HAlign_Right; VAlign = VAlign_Top;    break;
	case EOnScreenInputsCorner::BottomLeft:  HAlign = HAlign_Left;  VAlign = VAlign_Bottom; break;
	case EOnScreenInputsCorner::BottomRight: HAlign = HAlign_Right; VAlign = VAlign_Bottom; break;
	}

	AttachedContainer =
		SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign)
		.VAlign(VAlign)
		.Padding(Style.CornerPadding)
		[
			Overlay.ToSharedRef()
		];

	constexpr int32 OverlayZOrder = 10000; // above gameplay HUDs, below console
	UGameViewportClient* const ViewportForAttach = GEngine->GameViewport;
	ViewportForAttach->AddViewportWidgetContent(AttachedContainer.ToSharedRef(), OverlayZOrder);

	// Remember exactly which viewport now owns the widget.  Hide() removes
	// from THIS viewport (not whatever GEngine->GameViewport happens to be
	// then), so a viewport swap in-between can't leave the widget attached to
	// a different viewport while we tear the state down.
	AttachedViewport = ViewportForAttach;
}

void FOnScreenInputsManager::Hide()
{
	// Lifetime invariant: the STATE MUST OUTLIVE ANY WIDGET THAT READS IT.
	// Every OnScreenInputs widget holds a non-owning const FOnScreenInputState*
	// and dereferences it in OnPaint, so freeing the state while a widget is
	// still live-and-painting would be a use-after-free.
	//
	// We defend that invariant with TWO independent guarantees, so it holds
	// even if widget destruction is delayed by a stray surviving reference:
	//
	//   (a) Detach: null every widget's State pointer up-front.  A widget that
	//       somehow outlives this teardown (e.g. still parented in a viewport
	//       we failed to reach) will then early-out of OnPaint on the null
	//       check instead of dereferencing freed memory.  This is the primary
	//       safety net and does NOT depend on refcounts reaching zero.
	//
	//   (b) Detach from the correct viewport: remove the container from the
	//       viewport we ACTUALLY added it to (AttachedViewport), which may
	//       differ from GEngine->GameViewport after a viewport swap.
	//
	// After (a), freeing State is safe regardless of widget lifetime.

	// (a) Null the state pointers throughout the widget tree first.
	if (Overlay.IsValid())
	{
		Overlay->DetachState();
	}

	// (b) Remove from the exact viewport we attached to.
	if (UGameViewportClient* const Viewport = AttachedViewport.Get())
	{
		if (AttachedContainer.IsValid())
		{
			Viewport->RemoveViewportWidgetContent(AttachedContainer.ToSharedRef());
		}
	}
	AttachedViewport.Reset();

	UnbindInputMethodChanged();

	// Stop input callbacks that write into State.
	if (FSlateApplication::IsInitialized() && Processor.IsValid())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(Processor);
	}
	Processor.Reset();

	// Release our widget references (drops refcounts; destructs the tree when
	// no other reference survives).  Order relative to State no longer matters
	// for safety because of the detach in (a), but we still release widgets
	// first as good hygiene.
	Overlay.Reset();
	AttachedContainer.Reset();

	State.Reset();
}

// -----------------------------------------------------------------------------
// Trail pruning
// -----------------------------------------------------------------------------

void FOnScreenInputsManager::PruneTrails()
{
	const double Now = FPlatformTime::Seconds();
	const double MaxAge = static_cast<double>(FOnScreenInputsStyle::Get().TrailDuration);
	const double Cutoff = Now - MaxAge;

	auto PruneOne = [Cutoff](TArray<FStickTrailPoint>& Trail)
	{
		// Samples are recorded in monotonic time order, so the oldest are at
		// the front.  RemoveAt-from-front is O(n) but n is tiny (bounded by
		// TrailDuration × input frequency, ~60-120 points worst-case).
		int32 DropCount = 0;
		while (DropCount < Trail.Num() && Trail[DropCount].TimeSeconds < Cutoff)
		{
			++DropCount;
		}
		if (DropCount > 0)
		{
			Trail.RemoveAt(0, DropCount, EAllowShrinking::No);
		}
	};

	PruneOne(State->LeftStickTrail);
	PruneOne(State->RightStickTrail);
}

// -----------------------------------------------------------------------------
// Keyboard linger eviction
// -----------------------------------------------------------------------------

void FOnScreenInputsManager::PruneKeyboardLinger()
{
	const double Now       = FPlatformTime::Seconds();
	const double LingerSec = static_cast<double>(FOnScreenInputsStyle::Get().KeyboardLingerDuration);

	// Two-pass: first collect keys whose linger has elapsed (guarded against
	// currently-held keys, which should never appear here but the check is
	// belt-and-braces).  Then evict from ReleaseTime and PressedKeyOrder.
	// Preserving order in PressedKeyOrder requires RemoveSingle — never Swap.
	TArray<FKey, TInlineAllocator<16>> Expired;
	for (const TPair<FKey, double>& Pair : State->ReleaseTime)
	{
		if (State->PressedKeys.Contains(Pair.Key))
		{
			// Safety net: a held key must never have a live ReleaseTime entry.
			continue;
		}
		if ((Now - Pair.Value) >= LingerSec)
		{
			Expired.Add(Pair.Key);
		}
	}

	for (const FKey& Key : Expired)
	{
		State->ReleaseTime.Remove(Key);
		State->PressedKeyOrder.RemoveSingle(Key);
	}
}

void FOnScreenInputsManager::BindInputMethodChanged()
{
	if (!State || !GEngine || !GEngine->GameViewport || InputMethodChangedHandle.IsValid())
	{
		return;
	}

	const ULocalPlayer* LocalPlayer = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType != EWorldType::Game && Context.WorldType != EWorldType::PIE)
		{
			continue;
		}

		if (UWorld* World = Context.World())
		{
			LocalPlayer = World->GetFirstLocalPlayerFromController();
			if (LocalPlayer)
			{
				break;
			}
		}
	}

	if (!LocalPlayer)
	{
		return;
	}

	UCommonInputSubsystem* const Subsystem = UCommonInputSubsystem::Get(LocalPlayer);
	if (!Subsystem)
	{
		return;
	}

	CommonInputSubsystem = Subsystem;
	HandleInputMethodChanged(Subsystem->GetCurrentInputType());
	InputMethodChangedHandle = Subsystem->OnInputMethodChangedNative.AddRaw(this, &FOnScreenInputsManager::HandleInputMethodChanged);
}

void FOnScreenInputsManager::UnbindInputMethodChanged()
{
	if (UCommonInputSubsystem* const Subsystem = CommonInputSubsystem.Get())
	{
		if (InputMethodChangedHandle.IsValid())
		{
			Subsystem->OnInputMethodChangedNative.Remove(InputMethodChangedHandle);
		}
	}

	InputMethodChangedHandle.Reset();
	CommonInputSubsystem.Reset();
}

void FOnScreenInputsManager::HandleInputMethodChanged(const ECommonInputType NewInputType)
{
	if (State)
	{
		State->bIsGamepadInputActive = NewInputType == ECommonInputType::Gamepad;
	}
}

#endif // !UE_BUILD_SHIPPING
