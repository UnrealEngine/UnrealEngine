// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/OptionalFwd.h"
#include "Templates/FunctionFwd.h"

#define UE_API DOODLEEDITOR_API

struct FImageView;

namespace UE::Doodle
{

class UDoodleEditorToolboxContext;

struct FCaptureSceneOptions
{
	/**
	 * Whether to include the capture context, when the canvas has one, with the doodle drawing composited on top.
	 * A canvas with no context always captures the doodle drawing on its own.
	 */
	bool bIncludeContext = true;
};
/**
 * Captures the doodle drawing from the given context and if it succeeds, calls the given functor to process the image view of the scene
 * NOTE: A short-lived non-owning image view is passed through the functor and is only valid in the scope of the functor.
 * For cases that need to persist the data, copy the FImageView into a data struct that owns the memory allocation (e.g. FImage)
 * @return true if the functor was called and the functor returned true.
 */
UE_API bool CaptureScene(const UDoodleEditorToolboxContext* InContext, TFunctionRef<bool(FImageView)> InFunc, FCaptureSceneOptions InOptions);

/** Exports the scene image to a PNG. Returns true if operation succeeded. */
UE_API bool SaveImageAsPNG(FImageView InImageView, FString InFilepath, TOptional<FString> InFilename);

/** Exports the scene image as a Texture. Returns true if operation succeeded. */
UE_API bool SaveImageAsTexture(FImageView InImageView, FString InAssetPath, TOptional<FString> InAssetName);

} // UE::Doodle

#undef UE_API
