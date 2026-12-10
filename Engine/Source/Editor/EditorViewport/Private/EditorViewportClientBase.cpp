// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorViewportClientBase.h"

#include "SceneView.h"
#include "Engine/World.h"

FEditorViewportClientBase::FEditorViewportClientBase()
	: Viewport(nullptr)
	, ViewportType(LVT_Perspective)
	, EngineShowFlags(ESFIM_Editor)
	, LastEngineShowFlags(ESFIM_Game)
	, ViewIndex(INDEX_NONE)
	, bUsingOrbitCamera(false)
	, bCameraLock(false)
	, NearPlane(-1.0f)
	, FarPlane(0.0f)
{
}

FEditorViewportClientBase::~FEditorViewportClientBase()
{
}

bool FEditorViewportClientBase::IsOrtho() const
{
	return !IsPerspective();
}

bool FEditorViewportClientBase::IsCameraLocked() const
{
	return bCameraLock;
}

FSceneInterface* FEditorViewportClientBase::GetScene() const
{
	UWorld* World = GetWorld();
	if( World )
	{
		return World->Scene;
	}

	return NULL;
}

float FEditorViewportClientBase::GetNearClipPlane() const
{
	return (NearPlane < 0.0f) ? GNearClippingPlane : NearPlane;
}

void FEditorViewportClientBase::OverrideNearClipPlane(float InNearPlane)
{
	NearPlane = InNearPlane;
}

float FEditorViewportClientBase::GetFarClipPlaneOverride() const
{
	return FarPlane;
}

void FEditorViewportClientBase::OverrideFarClipPlane(const float InFarPlane)
{
	FarPlane = InFarPlane;
}
