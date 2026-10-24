// Copyright Epic Games, Inc. All Rights Reserved.

#include "Input/Events.h"
#include "Layout/ArrangedWidget.h"
#include "Widgets/SWidget.h"
#include "Widgets/SWindow.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Layout/WidgetPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Events)


/* Static initialization
 *****************************************************************************/

const FTouchKeySet FTouchKeySet::StandardSet(EKeys::LeftMouseButton);
const FTouchKeySet FTouchKeySet::EmptySet(EKeys::Invalid);

FFocusEvent::FFocusEvent()
	: Cause(EFocusCause::SetDirectly)
	, UserIndex(0)
{ }

FInputEvent::~FInputEvent() = default;

FPlatformUserId FInputEvent::GetPlatformUserId() const
{
	if (PlatformUserId.IsValid())
	{
		return PlatformUserId;
	}
	return IPlatformInputDeviceMapper::Get().GetUserForInputDevice(InputDeviceId);
}

FGeometry FInputEvent::FindGeometry(const TSharedRef<SWidget>& WidgetToFind) const
{
	return EventPath->FindArrangedWidget(WidgetToFind).Get(FArrangedWidget::GetNullWidget()).Geometry;
}

TSharedRef<SWindow> FInputEvent::GetWindow() const
{
	return EventPath->GetWindow();
}

FText FInputEvent::ToText() const
{
	return NSLOCTEXT("Events", "Unimplemented", "Unimplemented");
}

bool FInputEvent::IsPointerEvent() const
{
	return false;
}

bool FInputEvent::IsKeyEvent() const
{
	return false;
}

FCharacterEvent::~FCharacterEvent() = default;

FText FCharacterEvent::ToText() const
{
	return FText::Format( NSLOCTEXT("Events", "Char", "Char({0})"), FText::FromString(FString::ConstructFromPtrSize(&Character, 1)) );
}

FKeyEvent::FKeyEvent()
	: FInputEvent(FModifierKeysState(), 0, false)
	, Key()
	, CharacterCode(0)
	, KeyCode(0)
{
}

FKeyEvent::FKeyEvent(const FKey InKey,
	const FModifierKeysState& InModifierKeys,
	const uint32 InUserIndex,
	const bool bInIsRepeat,
	const uint32 InCharacterCode,
	const uint32 InKeyCode
)
	: FInputEvent(InModifierKeys, InUserIndex, bInIsRepeat)
	, Key(InKey)
	, CharacterCode(InCharacterCode)
	, KeyCode(InKeyCode)
{
}

FKeyEvent::FKeyEvent(const FKey InKey,
	const FModifierKeysState& InModifierKeys,
	const FInputDeviceId InDeviceId,
	const bool bInIsRepeat,
	const uint32 InCharacterCode,
	const uint32 InKeyCode,
	const TOptional<int32> InOptionalSlateUserIndex
)
	: FInputEvent(InModifierKeys, InDeviceId, bInIsRepeat)
	, Key(InKey)
	, CharacterCode(InCharacterCode)
	, KeyCode(InKeyCode)
{
	if (InOptionalSlateUserIndex.IsSet())
	{
		UserIndex = InOptionalSlateUserIndex.GetValue();
	}
}

FKeyEvent::FKeyEvent(const FKey InKey,
	const FModifierKeysState& InModifierKeys,
	const FInputDeviceId InDeviceId,
	const FPlatformUserId InPlatformUserId,
	const bool bInIsRepeat,
	const uint32 InCharacterCode,
	const uint32 InKeyCode,
	const TOptional<int32> InOptionalSlateUserIndex
)
	: FInputEvent(InModifierKeys, InDeviceId, InPlatformUserId, bInIsRepeat)
	, Key(InKey)
	, CharacterCode(InCharacterCode)
	, KeyCode(InKeyCode)
{
	if (InOptionalSlateUserIndex.IsSet())
	{
		UserIndex = InOptionalSlateUserIndex.GetValue();
	}
}

FKeyEvent::~FKeyEvent() = default;

FText FKeyEvent::ToText() const
{
	return FText::Format( NSLOCTEXT("Events", "Key", "Key({0})"), Key.GetDisplayName() );
}

bool FKeyEvent::IsKeyEvent() const
{
	return true;
}

FAnalogInputEvent::~FAnalogInputEvent() = default;

FText FAnalogInputEvent::ToText() const
{
	return FText::Format(NSLOCTEXT("Events", "AnalogInput", "AnalogInput(key:{0}, value:{1}"), GetKey().GetDisplayName(), AnalogValue);
}

FPointerEvent::~FPointerEvent() = default;

FText FPointerEvent::ToText() const
{
	return FText::Format( NSLOCTEXT("Events", "Pointer", "Pointer(key:{0}, pos:{1}x{2}, delta:{3}x{4})"), EffectingButton.GetDisplayName(), ScreenSpacePosition.X, ScreenSpacePosition.Y, CursorDelta.X, CursorDelta.Y);
}

bool FPointerEvent::IsPointerEvent() const
{
	return true;
}

FPointerEvent::FPointerEvent()
	: ScreenSpacePosition(FVector2f(0.f, 0.f))
	, LastScreenSpacePosition(FVector2f(0.f, 0.f))
	, CursorDelta(FVector2f(0.f, 0.f))
	, PressedButtons(FTouchKeySet::EmptySet)
	, EffectingButton()
	, PointerIndex(0)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(false)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{ }

FPointerEvent::FPointerEvent(
	FInputDeviceId InDeviceId,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const TSet<FKey>& InPressedButtons,
	const FModifierKeysState& InModifierKeys,
	EGestureEvent InGestureType,
	EGesturePhase InGesturePhase,
	const UE::Slate::FDeprecateVector2DParameter& InGestureDelta,
	bool bInIsDirectionInvertedFromDevice,
	const TOptional<int32> InOptionalSlateUserIndex)
	: FInputEvent(InModifierKeys, InDeviceId, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(LastScreenSpacePosition) - FVector2f(ScreenSpacePosition))
	, PressedButtons(InPressedButtons)
	, PointerIndex(0)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(InGestureType != EGestureEvent::None)
	, GestureType(InGestureType)
	, GesturePhase(InGesturePhase)
	, WheelOrGestureDelta(InGestureDelta)
	, bIsDirectionInvertedFromDevice(bInIsDirectionInvertedFromDevice)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{
	if (InOptionalSlateUserIndex.IsSet())
	{
		UserIndex = InOptionalSlateUserIndex.GetValue();
	}
}

FPointerEvent::FPointerEvent(
	FInputDeviceId InDeviceId,
	uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const TSet<FKey>& InPressedButtons,
	FKey InEffectingButton,
	float InWheelDelta,
	const FModifierKeysState& InModifierKeys,
	const TOptional<int32> InOptionalSlateUserIndex)
	: FInputEvent(InModifierKeys, InDeviceId, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(InPressedButtons)
	, EffectingButton(InEffectingButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(false)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, InWheelDelta)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{
	if (InOptionalSlateUserIndex.IsSet())
	{
		UserIndex = InOptionalSlateUserIndex.GetValue();
	}
}

FPointerEvent::FPointerEvent(
	const FInputDeviceId InDeviceId,
	const uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const float InForce,
	const bool bPressLeftMouseButton,
	const bool bInIsForceChanged,
	const bool bInIsFirstMove,
	const FModifierKeysState& InModifierKeys,
	const TOptional<int32> InOptionalSlateUserIndex)
: FInputEvent(InModifierKeys, InDeviceId, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(bPressLeftMouseButton ? FTouchKeySet::StandardSet : FTouchKeySet::EmptySet)
	, EffectingButton(EKeys::LeftMouseButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(InForce)
	, bIsTouchEvent(true)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0.0f)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(bInIsForceChanged)
	, bIsTouchFirstMove(bInIsFirstMove)
{
	if (InOptionalSlateUserIndex.IsSet())
	{
		UserIndex = InOptionalSlateUserIndex.GetValue();
	}
}

FPointerEvent::FPointerEvent(
	const FInputDeviceId InDeviceId,
	const uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const float InForce,
	const bool bPressLeftMouseButton,
	const bool bInIsForceChanged,
	const bool bInIsFirstMove,
	const FModifierKeysState& InModifierKeys,
	const uint32 InTouchpadIndex,
	const TOptional<int32> InOptionalSlateUserIndex)
: FInputEvent(InModifierKeys, InDeviceId, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(bPressLeftMouseButton ? FTouchKeySet::StandardSet : FTouchKeySet::EmptySet)
	, EffectingButton(EKeys::LeftMouseButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(InTouchpadIndex)
	, Force(InForce)
	, bIsTouchEvent(true)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0.0f)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(bInIsForceChanged)
	, bIsTouchFirstMove(bInIsFirstMove)
{
	if (InOptionalSlateUserIndex.IsSet())
	{
		UserIndex = InOptionalSlateUserIndex.GetValue();
	}
}

FPointerEvent::FPointerEvent(
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const TSet<FKey>& InPressedButtons,
	const FModifierKeysState& InModifierKeys,
	EGestureEvent InGestureType,
	EGesturePhase InGesturePhase,
	const UE::Slate::FDeprecateVector2DParameter& InGestureDelta,
	bool bInIsDirectionInvertedFromDevice
)
	: FInputEvent(InModifierKeys, 0, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(LastScreenSpacePosition) - FVector2f(ScreenSpacePosition))
	, PressedButtons(InPressedButtons)
	, PointerIndex(0)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(InGestureType != EGestureEvent::None)
	, GestureType(InGestureType)
	, GesturePhase(InGesturePhase)
	, WheelOrGestureDelta(InGestureDelta)
	, bIsDirectionInvertedFromDevice(bInIsDirectionInvertedFromDevice)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{ }

FPointerEvent::FPointerEvent(
	uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const TSet<FKey>& InPressedButtons,
	FKey InEffectingButton,
	float InWheelDelta,
	const FModifierKeysState& InModifierKeys
)
	: FInputEvent(InModifierKeys, 0, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(InPressedButtons)
	, EffectingButton(InEffectingButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(false)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, InWheelDelta)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{ }

FPointerEvent::FPointerEvent(
	uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InDelta,
	const TSet<FKey>& InPressedButtons,
	const FModifierKeysState& InModifierKeys
)
	: FInputEvent(InModifierKeys, 0, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(InDelta)
	, PressedButtons(InPressedButtons)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(false)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0.0f)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{ }

FPointerEvent::FPointerEvent(
	uint32 InUserIndex,
	uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const TSet<FKey>& InPressedButtons,
	FKey InEffectingButton,
	float InWheelDelta,
	const FModifierKeysState& InModifierKeys
)
	: FInputEvent(InModifierKeys, InUserIndex, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(InPressedButtons)
	, EffectingButton(InEffectingButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(false)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, InWheelDelta)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{ }

FPointerEvent::FPointerEvent(
	uint32 InUserIndex,
	uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InDelta,
	const TSet<FKey>& InPressedButtons,
	const FModifierKeysState& InModifierKeys
)
	: FInputEvent(InModifierKeys, InUserIndex, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(InDelta)
	, PressedButtons(InPressedButtons)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(1.0f)
	, bIsTouchEvent(false)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0.0f)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(false)
	, bIsTouchFirstMove(false)
{ }

FPointerEvent::FPointerEvent(
	const uint32 InUserIndex,
	const uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const float InForce,
	const bool bPressLeftMouseButton,
	const bool bInIsForceChanged,
	const bool bInIsFirstMove,
	const FModifierKeysState& InModifierKeys)
	: FInputEvent(InModifierKeys, InUserIndex, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(bPressLeftMouseButton ? FTouchKeySet::StandardSet : FTouchKeySet::EmptySet)
	, EffectingButton(EKeys::LeftMouseButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(0)
	, Force(InForce)
	, bIsTouchEvent(true)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0.0f)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(bInIsForceChanged)
	, bIsTouchFirstMove(bInIsFirstMove)
{
}

FPointerEvent::FPointerEvent(
	const uint32 InUserIndex,
	const uint32 InPointerIndex,
	const UE::Slate::FDeprecateVector2DParameter& InScreenSpacePosition,
	const UE::Slate::FDeprecateVector2DParameter& InLastScreenSpacePosition,
	const float InForce,
	const bool bPressLeftMouseButton,
	const bool bInIsForceChanged,
	const bool bInIsFirstMove,
	const FModifierKeysState& InModifierKeys,
	const uint32 InTouchpadIndex
)
	: FInputEvent(InModifierKeys, InUserIndex, false)
	, ScreenSpacePosition(InScreenSpacePosition)
	, LastScreenSpacePosition(InLastScreenSpacePosition)
	, CursorDelta(FVector2f(InScreenSpacePosition) - FVector2f(InLastScreenSpacePosition))
	, PressedButtons(bPressLeftMouseButton ? FTouchKeySet::StandardSet : FTouchKeySet::EmptySet)
	, EffectingButton(EKeys::LeftMouseButton)
	, PointerIndex(InPointerIndex)
	, TouchpadIndex(InTouchpadIndex)
	, Force(InForce)
	, bIsTouchEvent(true)
	, GestureType(EGestureEvent::None)
	, GesturePhase(EGesturePhase::None)
	, WheelOrGestureDelta(0.0f, 0.0f)
	, bIsDirectionInvertedFromDevice(false)
	, bIsTouchForceChanged(bInIsForceChanged)
	, bIsTouchFirstMove(bInIsFirstMove)
{ }
