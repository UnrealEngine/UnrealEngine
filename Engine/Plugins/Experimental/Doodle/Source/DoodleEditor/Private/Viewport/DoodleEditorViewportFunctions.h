// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Templates/FunctionFwd.h"
#include "Templates/SharedPointerFwd.h"

class FText;
class SEditorViewport;

namespace UE::Doodle
{

struct FDoodleScene;

/** Opens the doodle canvas in the viewport. Does nothing if it is already open */
void OpenViewportCanvas(TSharedPtr<SEditorViewport> InEditorViewport);

/** Finds the doodle scene associated with the viewport, if any */
const FDoodleScene* FindViewportScene(TSharedPtr<SEditorViewport> InEditorViewport);

/** Calls the given functor for the doodle scene associated with the viewport, if any */
void ModifyViewportScene(TSharedPtr<SEditorViewport> InEditorViewport, FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc, bool bInTransact);

} // UE::Doodle
