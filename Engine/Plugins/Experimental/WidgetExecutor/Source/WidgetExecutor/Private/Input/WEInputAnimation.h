// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Input/WEInputCapture.h"

struct FPointerEvent;

namespace UE::WidgetExecutor::Private
{
	/**
	 * Shows one pointer event an action sent, for a person watching or a recording: a ring that grows and fades
	 * where a button or a finger goes down, one that shrinks where it comes up, and a dot at each move, which
	 * together trace a drag. Drawn by an overlay added to the window under the event, which never takes input and
	 * removes itself once its animations end. Unlike the Widget Reflector's demo mode, it needs no Slate debugging,
	 * so it works in Shipping builds, and it only shows input the caller asked to see.
	 *
	 * Does nothing for a point on no window, or on a window that has no overlay to draw in.
	 */
	void ShowPointerInputAnimation(EInputStep Step, const FPointerEvent& PointerEvent);

	/** Removes every animation overlay now, for the teardown of the subsystem. */
	void RemoveInputAnimations();
}
