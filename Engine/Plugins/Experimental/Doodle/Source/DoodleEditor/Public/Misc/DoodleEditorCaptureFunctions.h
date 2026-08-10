// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/FunctionFwd.h"

#define UE_API DOODLEEDITOR_API

struct FImageView;

namespace UE::Doodle
{

class UDoodleEditorToolboxContext;

struct FCaptureSceneOptions
{
	/** Whether to include the capture context with the doodle drawing composited on top, or only include the doodle drawing. */
	bool bIncludeContext = true;
};
/**
 * Captures the doodle drawing from the given context and if it succeeds, calls the given functor to process the image view of the scene
 * NOTE: A short-lived non-owning image view is passed through the functor and is only valid in the scope of the functor.
 * For cases that need to persist the data, copy the FImageView into a data struct that owns the memory allocation (e.g. FImage)
 */
UE_API void CaptureScene(const UDoodleEditorToolboxContext* InContext, TFunctionRef<void(FImageView)> InFunc, FCaptureSceneOptions InOptions);

struct FExportSceneOptions
{
	/** Whether the image should be saved to an asset */
	bool bOutputAsset = true;
	/** Whether the image should be saved as a png */
	bool bOutputPng = true;
	/** If bOutputAsset is true, the directory path to output the asset to. If empty or invalid, will default to /Game/Developers/[User]/Doodles/ */
	FString OutputAssetPath;
	/** If bOutputPng is true, the directory path to output the png to. If empty, will default to /Saved/Doodles/ */
	FString OutputPngPath;
};
/**
 * Exports the scene image given the options above. At least one output option needs to be set to true.
 * @return true if image was valid and export was successful on all the output options set to true. Returns false if at least one failed, or if no output option was set to true.
 */
UE_API bool ExportSceneImage(FImageView InImageView, FExportSceneOptions InOptions);

} // UE::Doodle

#undef UE_API
