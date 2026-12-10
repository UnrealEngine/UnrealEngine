// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Rendering/RenderingCommon.h"
#include "Input/NavigationReply.h"
#include "PixelFormat.h"

EPixelFormat ISlateViewport::GetSceneTargetFormat() const
{
	return EPixelFormat::PF_Unknown;
}

FCursorReply ISlateViewport::OnCursorQuery( const FGeometry& MyGeometry, const FPointerEvent& CursorEvent )
{
	return FCursorReply::Unhandled();
}

FReply ISlateViewport::OnMouseButtonDown( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnMouseButtonUp( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnMouseWheel( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnMouseButtonDoubleClick( const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnKeyDown( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnKeyUp( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnAnalogValueChanged( const FGeometry& MyGeometry, const FAnalogInputEvent& InAnalogInputEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnKeyChar( const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnFocusReceived( const FFocusEvent& InFocusEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnTouchStarted( const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnTouchMoved( const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnTouchEnded( const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnTouchForceChanged( const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnTouchFirstMove( const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnTouchGesture( const FGeometry& MyGeometry, const FPointerEvent& InGestureEvent )
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnMotionDetected( const FGeometry& MyGeometry, const FMotionEvent& InMotionEvent )
{
	return FReply::Unhandled();
}

FPopupMethodReply ISlateViewport::OnQueryPopupMethod() const
{
	return FPopupMethodReply::Unhandled();
}

FNavigationReply ISlateViewport::OnNavigation( const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent )
{
	return FNavigationReply::Stop();
}

FReply ISlateViewport::OnRequestWindowClose()
{
	return FReply::Unhandled();
}

FReply ISlateViewport::OnViewportActivated(const FWindowActivateEvent& InActivateEvent)
{
	return FReply::Unhandled();
}
