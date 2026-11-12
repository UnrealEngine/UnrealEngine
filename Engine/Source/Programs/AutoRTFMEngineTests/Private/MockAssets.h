// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Arranges for in-memory stand-ins to be created for the assets that various actor,
// widget and gizmo class default objects load from their constructors, so those loads
// resolve to mocks instead of deserializing real packages or failing to find anything.
//
// The mocks are created during ProcessNewlyLoadedUObjects, in the window after
// class properties have been reflected but before any class default object is
// constructed. That is early enough for the editor CDOs that load these assets
// during construction, and late enough that reflection can populate the mock data
// asset. Call this once, before the first ProcessNewlyLoadedUObjects.
//
// TODO(UE-249956): Once object loading is banned from CDO construction, all of
// this filth should be removable.
void RegisterMockAssets();
