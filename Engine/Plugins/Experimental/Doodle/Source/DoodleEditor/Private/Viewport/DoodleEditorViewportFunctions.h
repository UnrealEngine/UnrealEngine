// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Templates/SharedPointerFwd.h"

class SEditorViewport;

namespace UE::Doodle
{

class SEditorCanvas;
struct FDoodleScene;

/** Opens the doodle canvas in the viewport. Returns the canvas (already opened or newly opened), or null. */
TSharedPtr<SEditorCanvas> OpenViewportCanvas(TSharedPtr<SEditorViewport> InEditorViewport);

/** Finds the doodle scene associated with the viewport, if any */
const FDoodleScene* FindViewportScratchScene(TSharedPtr<SEditorViewport> InEditorViewport);

} // UE::Doodle
