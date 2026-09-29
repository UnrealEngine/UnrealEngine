// Copyright Epic Games, Inc. All Rights Reserved.

#include "InputReplayPlayer.h"

#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/PlatformTime.h"
#include "InputReplayLog.h"
#include "InputReplayRecordingMessageHandler.h"
#include "InputReplaySerialization.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/SWindow.h"

FInputReplayPlayer::~FInputReplayPlayer()
{
	Stop();
}

bool FInputReplayPlayer::LoadFile(const FString& InFilePath, const FPlaybackOptions& InOptions, FString& OutError)
{
	check(IsInGameThread());

	if (bPlaying)
	{
		OutError = TEXT("Already playing.");
		return false;
	}

	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *InFilePath))
	{
		OutError = FString::Printf(TEXT("Could not read '%s'."), *InFilePath);
		return false;
	}

	return LoadFromLines(Lines, InFilePath, InOptions, OutError);
}

bool FInputReplayPlayer::LoadFromContent(const FString& Content, const FString& SourceLabel, const FPlaybackOptions& InOptions, FString& OutError)
{
	check(IsInGameThread());

	if (bPlaying)
	{
		OutError = TEXT("Already playing.");
		return false;
	}

	TArray<FString> Lines;
	Content.ParseIntoArrayLines(Lines, /*CullEmpty*/ false);
	return LoadFromLines(Lines, SourceLabel, InOptions, OutError);
}

bool FInputReplayPlayer::LoadFromLines(const TArray<FString>& Lines, const FString& SourceLabel, const FPlaybackOptions& InOptions, FString& OutError)
{
	Events.Reset();
	Header = FInputReplayFileHeader();

	bool bParsedHeader = false;
	int32 MalformedLines = 0;
	for (const FString& Line : Lines)
	{
		if (Line.TrimStartAndEnd().IsEmpty())
		{
			continue;
		}

		if (!bParsedHeader && UE::InputReplay::TryParseHeaderLine(Line, Header))
		{
			bParsedHeader = true;
			continue;
		}

		FInputReplayEvent Event;
		if (UE::InputReplay::TryParseEventLine(Line, Event))
		{
			Events.Add(MoveTemp(Event));
		}
		else
		{
			// A truncated final line is expected in crash captures; anything else
			// is counted and reported below rather than aborting the load.
			++MalformedLines;
		}
	}

	if (Events.IsEmpty())
	{
		OutError = FString::Printf(TEXT("'%s' contains no parsable input events."), *SourceLabel);
		return false;
	}

	if (MalformedLines > 0)
	{
		UE_LOGF(LogInputReplay, Warning, "Skipped %d malformed line(s) in '%ls'.", MalformedLines, *SourceLabel);
	}

	// The recorder appends in drain order, which can interleave the two channel
	// streams slightly out of timestamp order; playback wants one timeline.
	Events.StableSort([](const FInputReplayEvent& A, const FInputReplayEvent& B)
	{
		return A.TimeSeconds < B.TimeSeconds;
	});

	FilePath = SourceLabel;
	Options = InOptions;
	Options.TimeScale = FMath::Max(Options.TimeScale, UE_KINDA_SMALL_NUMBER);
	NextEventIndex = 0;
	DispatchedCount = 0;
	return true;
}

bool FInputReplayPlayer::StartLoaded(FString& OutError)
{
	check(IsInGameThread());

	if (bPlaying)
	{
		OutError = TEXT("Already playing.");
		return false;
	}

	if (Events.IsEmpty())
	{
		OutError = TEXT("No recording loaded.");
		return false;
	}

	if (!FGenericPlatformInputPump::Get().GetApplication().IsValid())
	{
		OutError = TEXT("No platform application registered (headless process?).");
		return false;
	}

	NextEventIndex = 0;
	DispatchedCount = 0;
	StartCycles = FPlatformTime::Cycles64();
	bPlaying = true;

	UE_LOGF(LogInputReplay, Log, "Playing back %d input events from '%ls' (%.2fs span, x%.2f)%ls.",
		Events.Num(), *FilePath, Events.Last().TimeSeconds, Options.TimeScale, Options.bLoop ? TEXT(", looping") : TEXT(""));
	return true;
}

bool FInputReplayPlayer::LoadAndPlay(const FString& InFilePath, const FPlaybackOptions& InOptions, FString& OutError)
{
	return LoadFile(InFilePath, InOptions, OutError) && StartLoaded(OutError);
}

void FInputReplayPlayer::Stop()
{
	check(IsInGameThread());

	if (!bPlaying)
	{
		return;
	}

	// A replayed event can re-enter here (e.g. a recorded keystroke runs
	// Input.Replay.Stop in the console). Mutating playback state under the
	// dispatch loop would pull Events out from beneath it, so defer: the loop
	// halts on bStopRequested and the next Tick performs the actual stop.
	if (bDispatching)
	{
		bStopRequested = true;
		return;
	}

	ReleaseHeldInputs();
	bPlaying = false;

	UE_LOGF(LogInputReplay, Log, "Stopped playback of '%ls' (%d/%d events dispatched).", *FilePath, DispatchedCount, Events.Num());
}

double FInputReplayPlayer::GetElapsedSeconds() const
{
	if (!bPlaying)
	{
		return 0.0;
	}
	return FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles) * Options.TimeScale;
}

void FInputReplayPlayer::Tick()
{
	check(IsInGameThread());

	if (bStopRequested)
	{
		bStopRequested = false;
		Stop();
	}

	if (!bPlaying)
	{
		return;
	}

	const double Elapsed = GetElapsedSeconds();
	{
		TGuardValue<bool> DispatchGuard(bDispatching, true);
		while (!bStopRequested && NextEventIndex < Events.Num() && Events[NextEventIndex].TimeSeconds <= Elapsed)
		{
			// Dispatch a copy: a replayed event can synchronously re-enter this
			// player (recorded console commands), and while LoadAndPlay refuses
			// re-entry and Stop defers, a reference into Events must never be
			// held across arbitrary Slate processing.
			const FInputReplayEvent EventCopy = Events[NextEventIndex];
			++NextEventIndex;
			++DispatchedCount;

			// Counted so progress still reaches the event count, but not reported
			// as played: DispatchEvent does not replay these.
			if (EventCopy.Payload.IsType<FInputEventDeviceMappingChange>() || EventCopy.Payload.IsType<FInputEventFlush>())
			{
				continue;
			}

			DispatchEvent(EventCopy);

			if (UE_LOG_ACTIVE(LogInputReplay, Verbose))
			{
				UE_LOGF(LogInputReplay, Verbose, "Played %ls", *UE::InputReplay::EventToJsonLine(EventCopy));
			}
			OnEventDispatched.ExecuteIfBound(EventCopy);
		}

		// Kept inside the dispatch guard: ReleaseHeldInputs below synthesizes
		// releases that can re-enter Stop() (a recorded input bound to
		// Input.Replay.Stop). The guard makes that Stop() defer via bStopRequested
		// instead of running the full stop path under us and then rewinding
		// NextEventIndex/StartCycles on an already-stopped player.
		if (!bStopRequested && NextEventIndex >= Events.Num())
		{
			if (Options.bLoop)
			{
				// Release anything the recording left held so the next pass starts
				// from a neutral input state, then rewind the clock.
				ReleaseHeldInputs();
				NextEventIndex = 0;
				StartCycles = FPlatformTime::Cycles64();
			}
			else
			{
				UE_LOGF(LogInputReplay, Log, "Playback of '%ls' finished (%d events).", *FilePath, DispatchedCount);
				ReleaseHeldInputs();
				bPlaying = false;
			}
		}
	}
}

void FInputReplayPlayer::ResolveUserAndDevice(FPlatformUserId& InOutUser, FInputDeviceId& InOutDevice) const
{
	if (Options.bRemapToPrimaryUser)
	{
		IPlatformInputDeviceMapper& Mapper = IPlatformInputDeviceMapper::Get();
		InOutUser = Mapper.GetPrimaryPlatformUser();
		InOutDevice = Mapper.GetDefaultInputDevice();
	}
}

TSharedPtr<FGenericWindow> FInputReplayPlayer::ResolveTargetWindow() const
{
	if (FSlateApplication::IsInitialized())
	{
		TSharedPtr<SWindow> ActiveWindow = FSlateApplication::Get().GetActiveTopLevelWindow();
		if (ActiveWindow.IsValid())
		{
			return ActiveWindow->GetNativeWindow();
		}
	}
	return nullptr;
}

void FInputReplayPlayer::MoveCursorTo(const FVector2D& Position) const
{
	TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
	if (App.IsValid() && App->Cursor.IsValid())
	{
		App->Cursor->SetPosition(FMath::RoundToInt32(Position.X), FMath::RoundToInt32(Position.Y));
	}
}

void FInputReplayPlayer::DispatchEvent(const FInputReplayEvent& Event)
{
	TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
	if (!App.IsValid())
	{
		return;
	}

	const TSharedRef<FGenericApplicationMessageHandler> Handler = App->GetMessageHandler();

	// Injection scope: lets a consume-real-input recording wrapper distinguish
	// these calls from hardware. Channel scope: if the handler is the
	// input-thread proxy, the event is enqueued on its recorded lane.
	FInputReplayInjectionScope InjectionScope;
	FGenericPlatformInputPump::FScopedInputChannel ChannelScope(Event.Channel);

	if (const FInputEventKeyChar* KeyChar = Event.Payload.TryGet<FInputEventKeyChar>())
	{
		Handler->OnKeyChar(KeyChar->Character, KeyChar->bRepeat);
	}
	else if (const FInputEventKeyDown* KeyDown = Event.Payload.TryGet<FInputEventKeyDown>())
	{
		HeldKeys.Add(KeyDown->KeyCode, KeyDown->CharacterCode);
		Handler->OnKeyDown(KeyDown->KeyCode, KeyDown->CharacterCode, KeyDown->bRepeat);
	}
	else if (const FInputEventKeyUp* KeyUp = Event.Payload.TryGet<FInputEventKeyUp>())
	{
		HeldKeys.Remove(KeyUp->KeyCode);
		Handler->OnKeyUp(KeyUp->KeyCode, KeyUp->CharacterCode, KeyUp->bRepeat);
	}
	else if (const FInputEventMouseDown* MouseDown = Event.Payload.TryGet<FInputEventMouseDown>())
	{
		HeldMouseButtons.Add(static_cast<int32>(MouseDown->Button));
		const TSharedPtr<FGenericWindow> Window = Event.bHadWindow ? ResolveTargetWindow() : nullptr;
		if (MouseDown->CursorPos.IsSet())
		{
			MoveCursorTo(MouseDown->CursorPos.GetValue());
			Handler->OnMouseDown(Window, MouseDown->Button, MouseDown->CursorPos.GetValue());
		}
		else
		{
			if (Event.CursorSnapshot.IsSet())
			{
				MoveCursorTo(Event.CursorSnapshot.GetValue());
			}
			Handler->OnMouseDown(Window, MouseDown->Button);
		}
	}
	else if (const FInputEventMouseUp* MouseUp = Event.Payload.TryGet<FInputEventMouseUp>())
	{
		HeldMouseButtons.Remove(static_cast<int32>(MouseUp->Button));
		if (MouseUp->CursorPos.IsSet())
		{
			MoveCursorTo(MouseUp->CursorPos.GetValue());
			Handler->OnMouseUp(MouseUp->Button, MouseUp->CursorPos.GetValue());
		}
		else
		{
			if (Event.CursorSnapshot.IsSet())
			{
				MoveCursorTo(Event.CursorSnapshot.GetValue());
			}
			Handler->OnMouseUp(MouseUp->Button);
		}
	}
	else if (const FInputEventMouseDoubleClick* DoubleClick = Event.Payload.TryGet<FInputEventMouseDoubleClick>())
	{
		// A double-click presses the button; its matching release arrives as a
		// separate MouseUp. Track it as held (like MouseDown) so a stop between
		// the two still synthesizes the release in ReleaseHeldInputs instead of
		// leaving Slate with the button logically down.
		HeldMouseButtons.Add(static_cast<int32>(DoubleClick->Button));
		const TSharedPtr<FGenericWindow> Window = Event.bHadWindow ? ResolveTargetWindow() : nullptr;
		if (DoubleClick->CursorPos.IsSet())
		{
			MoveCursorTo(DoubleClick->CursorPos.GetValue());
			Handler->OnMouseDoubleClick(Window, DoubleClick->Button, DoubleClick->CursorPos.GetValue());
		}
		else
		{
			if (Event.CursorSnapshot.IsSet())
			{
				MoveCursorTo(Event.CursorSnapshot.GetValue());
			}
			Handler->OnMouseDoubleClick(Window, DoubleClick->Button);
		}
	}
	else if (const FInputEventMouseWheel* Wheel = Event.Payload.TryGet<FInputEventMouseWheel>())
	{
		if (Wheel->CursorPos.IsSet())
		{
			MoveCursorTo(Wheel->CursorPos.GetValue());
			Handler->OnMouseWheel(Wheel->Delta, Wheel->CursorPos.GetValue());
		}
		else
		{
			if (Event.CursorSnapshot.IsSet())
			{
				MoveCursorTo(Event.CursorSnapshot.GetValue());
			}
			Handler->OnMouseWheel(Wheel->Delta);
		}
	}
	else if (Event.Payload.IsType<FInputEventMouseMove>())
	{
		// Slate resolves OnMouseMove against the live OS cursor, so restore the
		// recorded position first; without a snapshot the move is meaningless.
		if (Event.CursorSnapshot.IsSet())
		{
			MoveCursorTo(Event.CursorSnapshot.GetValue());
			Handler->OnMouseMove();
		}
	}
	else if (const FInputEventRawMouseMove* RawMove = Event.Payload.TryGet<FInputEventRawMouseMove>())
	{
		Handler->OnRawMouseMove(RawMove->X, RawMove->Y);
	}
	else if (Event.Payload.IsType<FInputEventCursorSet>())
	{
		if (Event.CursorSnapshot.IsSet())
		{
			MoveCursorTo(Event.CursorSnapshot.GetValue());
		}
		Handler->OnCursorSet();
	}
	else if (const FInputEventControllerAnalog* Analog = Event.Payload.TryGet<FInputEventControllerAnalog>())
	{
		FPlatformUserId User = Analog->PlatformUser;
		FInputDeviceId Device = Analog->InputDevice;
		ResolveUserAndDevice(User, Device);
		Handler->OnControllerAnalog(Analog->KeyName, User, Device, Analog->AnalogValue);
	}
	else if (const FInputEventControllerButton* Button = Event.Payload.TryGet<FInputEventControllerButton>())
	{
		FPlatformUserId User = Button->PlatformUser;
		FInputDeviceId Device = Button->InputDevice;
		ResolveUserAndDevice(User, Device);
		if (Button->bPressed)
		{
			HeldControllerButtons.Add(MakeTuple(Button->KeyName, User.GetInternalId(), Device.GetId()));
			Handler->OnControllerButtonPressed(Button->KeyName, User, Device, Button->bRepeat);
		}
		else
		{
			HeldControllerButtons.Remove(MakeTuple(Button->KeyName, User.GetInternalId(), Device.GetId()));
			Handler->OnControllerButtonReleased(Button->KeyName, User, Device, Button->bRepeat);
		}
	}
	else if (Event.Payload.IsType<FInputEventBeginGesture>())
	{
		Handler->OnBeginGesture();
	}
	else if (Event.Payload.IsType<FInputEventEndGesture>())
	{
		Handler->OnEndGesture();
	}
	else if (const FInputEventTouchGesture* TouchGesture = Event.Payload.TryGet<FInputEventTouchGesture>())
	{
		Handler->OnTouchGesture(TouchGesture->GestureType, TouchGesture->Delta, TouchGesture->WheelDelta, TouchGesture->bIsDirectionInvertedFromDevice);
	}
	else if (const FInputEventNativeGesture* NativeGesture = Event.Payload.TryGet<FInputEventNativeGesture>())
	{
		FPlatformUserId User = NativeGesture->PlatformUser;
		FInputDeviceId Device = NativeGesture->InputDevice;
		ResolveUserAndDevice(User, Device);
		switch (NativeGesture->Phase)
		{
		case ENativeGesturePhase::Begin:
			Handler->OnNativeGestureBegin(NativeGesture->GestureType, NativeGesture->Delta, NativeGesture->Value, NativeGesture->bIsDirectionInvertedFromDevice, User, Device);
			break;
		case ENativeGesturePhase::Update:
			Handler->OnNativeGestureUpdate(NativeGesture->GestureType, NativeGesture->Delta, NativeGesture->Value, NativeGesture->bIsDirectionInvertedFromDevice, User, Device);
			break;
		case ENativeGesturePhase::End:
			Handler->OnNativeGestureEnd(NativeGesture->GestureType, NativeGesture->Delta, NativeGesture->Value, NativeGesture->bIsDirectionInvertedFromDevice, User, Device);
			break;
		}
	}
	else if (const FInputEventTouch* Touch = Event.Payload.TryGet<FInputEventTouch>())
	{
		FPlatformUserId User = Touch->PlatformUser;
		FInputDeviceId Device = Touch->InputDevice;
		ResolveUserAndDevice(User, Device);
		switch (Touch->Phase)
		{
		case ETouchEventPhase::Started:
		{
			HeldTouches.Add(Touch->TouchIndex, MakeTuple(Touch->Location, User.GetInternalId(), Device.GetId()));
			const TSharedPtr<FGenericWindow> Window = Event.bHadWindow ? ResolveTargetWindow() : nullptr;
			Handler->OnTouchStarted(Window, Touch->Location, Touch->Force, Touch->TouchIndex, User, Device);
			break;
		}
		case ETouchEventPhase::Moved:
			HeldTouches.Add(Touch->TouchIndex, MakeTuple(Touch->Location, User.GetInternalId(), Device.GetId()));
			Handler->OnTouchMoved(Touch->Location, Touch->Force, Touch->TouchIndex, User, Device);
			break;
		case ETouchEventPhase::Ended:
			HeldTouches.Remove(Touch->TouchIndex);
			Handler->OnTouchEnded(Touch->Location, Touch->TouchIndex, User, Device);
			break;
		case ETouchEventPhase::ForceChanged:
			Handler->OnTouchForceChanged(Touch->Location, Touch->Force, Touch->TouchIndex, User, Device);
			break;
		case ETouchEventPhase::FirstMove:
			HeldTouches.Add(Touch->TouchIndex, MakeTuple(Touch->Location, User.GetInternalId(), Device.GetId()));
			Handler->OnTouchFirstMove(Touch->Location, Touch->Force, Touch->TouchIndex, User, Device);
			break;
		}
	}
	else if (const FInputEventMotion* Motion = Event.Payload.TryGet<FInputEventMotion>())
	{
		FPlatformUserId User = Motion->PlatformUser;
		FInputDeviceId Device = Motion->InputDevice;
		ResolveUserAndDevice(User, Device);
		Handler->OnMotionDetected(Motion->Tilt, Motion->RotationRate, Motion->Gravity, Motion->Acceleration, User, Device);
	}
	// FInputEventDeviceMappingChange and FInputEventFlush are recorded so a
	// recording shows device reconnects and pipeline flushes, but they are not
	// replayed: re-mapping devices or flushing consumers would act on the live
	// session's device state, not the recorded one.
}

void FInputReplayPlayer::ReleaseHeldInputs()
{
	TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
	if (!App.IsValid())
	{
		HeldKeys.Empty();
		HeldMouseButtons.Empty();
		HeldControllerButtons.Empty();
		HeldTouches.Empty();
		return;
	}

	const TSharedRef<FGenericApplicationMessageHandler> Handler = App->GetMessageHandler();
	FInputReplayInjectionScope InjectionScope;

	// Move each container out before iterating: a synthesized release entering
	// Slate can re-enter Stop -> ReleaseHeldInputs, which must find empty
	// containers rather than the ones being walked.
	{
		FGenericPlatformInputPump::FScopedInputChannel ChannelScope(EInputEventChannel::Platform);

		const TMap<int32, uint32> KeysToRelease = MoveTemp(HeldKeys);
		HeldKeys.Reset();
		for (const TPair<int32, uint32>& Key : KeysToRelease)
		{
			Handler->OnKeyUp(Key.Key, Key.Value, /*IsRepeat*/ false);
		}

		const TSet<int32> MouseButtonsToRelease = MoveTemp(HeldMouseButtons);
		HeldMouseButtons.Reset();
		for (int32 Button : MouseButtonsToRelease)
		{
			Handler->OnMouseUp(static_cast<EMouseButtons::Type>(Button));
		}

		const TMap<int32, TTuple<FVector2D, int32, int32>> TouchesToRelease = MoveTemp(HeldTouches);
		HeldTouches.Reset();
		for (const TPair<int32, TTuple<FVector2D, int32, int32>>& Touch : TouchesToRelease)
		{
			Handler->OnTouchEnded(Touch.Value.Get<0>(), Touch.Key, FPlatformUserId::CreateFromInternalId(Touch.Value.Get<1>()), FInputDeviceId::CreateFromInternalId(Touch.Value.Get<2>()));
		}
	}

	{
		FGenericPlatformInputPump::FScopedInputChannel ChannelScope(EInputEventChannel::Game);

		const TSet<TTuple<FName, int32, int32>> ControllerButtonsToRelease = MoveTemp(HeldControllerButtons);
		HeldControllerButtons.Reset();
		for (const TTuple<FName, int32, int32>& Button : ControllerButtonsToRelease)
		{
			Handler->OnControllerButtonReleased(Button.Get<0>(), FPlatformUserId::CreateFromInternalId(Button.Get<1>()), FInputDeviceId::CreateFromInternalId(Button.Get<2>()), /*IsRepeat*/ false);
		}
	}
}
