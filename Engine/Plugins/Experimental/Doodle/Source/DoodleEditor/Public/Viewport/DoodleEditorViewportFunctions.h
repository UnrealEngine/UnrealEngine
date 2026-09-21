// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Templates/SharedPointerFwd.h"

#define UE_API DOODLEEDITOR_API

class SEditorViewport;

namespace UE::Doodle
{

class SEditorCanvas;
struct FDoodleScene;
struct FShareRequest;

/** Opens the doodle canvas in the viewport. Returns the canvas (already opened or newly opened), or null. */
TSharedPtr<SEditorCanvas> OpenViewportCanvas(TSharedPtr<SEditorViewport> InEditorViewport);

/** Finds the doodle scene associated with the viewport, if any */
UE_API const FDoodleScene* FindViewportScratchScene(TSharedPtr<const SEditorViewport> InEditorViewport);

/** Finds the editor viewport associated with the given share request, if any. */
UE_API TSharedPtr<SEditorViewport> FindEditorViewport(const FShareRequest& InRequest);

} // UE::Doodle

#undef UE_API
