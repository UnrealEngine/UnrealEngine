// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorViewportClientBase.h"
#include "Engine/EngineBaseTypes.h"
#include "InputCoreTypes.h"
#include "LevelViewportType.h"
#include "SceneView.h"
#include "UnrealClient.h"

/**
 * Contains information about a mouse cursor position within a viewport, transformed into the correct coordinate
 * system for the viewport.
 */
struct FViewportCursorLocation
{
public:
	FViewportCursorLocation( const FSceneView* View, FEditorViewportClientBase* InViewportClient, int32 X, int32 Y, const bool bInClampToBounds = true )
		: Origin(ForceInit), Direction(ForceInit), CursorPos(X, Y)
	{
		const FVector4 ScreenPos = View->CursorToScreen(static_cast<float>(X), static_cast<float>(Y), 0.0f, bInClampToBounds);

		const FMatrix InvViewMatrix = View->ViewMatrices.GetViewToWorld();
		const FMatrix InvProjMatrix = View->ViewMatrices.GetClipToView();

		const double ScreenX = ScreenPos.X;
		const double ScreenY = ScreenPos.Y;

		ViewportClient = InViewportClient;

		if (ViewportClient->IsPerspective())
		{
			Origin = View->ViewMatrices.GetViewOrigin();
			Direction = InvViewMatrix.TransformVector(FVector(InvProjMatrix.TransformFVector4(FVector4(ScreenX * GNearClippingPlane, ScreenY * GNearClippingPlane, 0.0f, GNearClippingPlane)))).GetSafeNormal();
		}
		else
		{
			Origin = InvViewMatrix.TransformFVector4(InvProjMatrix.TransformFVector4(FVector4(ScreenX, ScreenY, 0.5f, 1.0f)));
			Direction = InvViewMatrix.TransformVector(FVector(0, 0, 1)).GetSafeNormal();
		}
	}

	virtual ~FViewportCursorLocation() {}

	const FVector&		GetOrigin()			const	{ return Origin; }
	const FVector&		GetDirection()		const	{ return Direction; }
	const FIntPoint&	GetCursorPos()		const	{ return CursorPos; }
	ELevelViewportType	GetViewportType()	const	{ return ViewportClient->GetViewportType(); }
	FEditorViewportClientBase*	GetViewportClient()	const	{ return ViewportClient; }

private:
	FVector	Origin;
	FVector	Direction;
	FIntPoint CursorPos;
	FEditorViewportClientBase* ViewportClient;
};

struct FViewportClick : public FViewportCursorLocation
{
public:
	FViewportClick( const FSceneView* View, FEditorViewportClientBase* ViewportClient, FKey InKey, EInputEvent InEvent, int32 X, int32 Y )
		: FViewportCursorLocation(View, ViewportClient, X, Y)
		, Key(InKey), Event(InEvent)
	{
		FViewport* const Viewport = ViewportClient->GetViewport();
		ControlDown = Viewport->KeyState(EKeys::LeftControl) || Viewport->KeyState(EKeys::RightControl);
		ShiftDown = Viewport->KeyState(EKeys::LeftShift) || Viewport->KeyState(EKeys::RightShift);
		AltDown = Viewport->KeyState(EKeys::LeftAlt) || Viewport->KeyState(EKeys::RightAlt);
	}

	virtual ~FViewportClick() {}

	/** @return The 2D screenspace cursor position of the mouse when it was clicked. */
	const FIntPoint&	GetClickPos()	const	{ return GetCursorPos(); }
	const FKey&			GetKey()		const	{ return Key; }
	EInputEvent			GetEvent()		const	{ return Event; }

	virtual bool	IsControlDown()	const			{ return ControlDown; }
	virtual bool	IsShiftDown()	const			{ return ShiftDown; }
	virtual bool	IsAltDown()		const			{ return AltDown; }

private:
	FKey		Key;
	EInputEvent	Event;
	bool		ControlDown,
				ShiftDown,
				AltDown;
};
