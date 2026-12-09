// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Erasers/DoodleEraserDesc.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/Platform.h"
#include "Misc/Guid.h"
#include "Tools/DoodleSlateTool.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FEraseArea;
struct FSlateToolContext;
struct FSlateToolPaintArgs;

/** Tool that erases the area of a drawn shape from the primitives under it. The erased area moves with each primitive. */
struct FSlateAreaEraseTool
{
	UE_API FSlateAreaEraseTool(FSlateTool InShapeTool, const FEraserStyle& InStyle);
	UE_API void OnStart(const FSlateToolContext& InContext);
	UE_API void OnUpdate(const FSlateToolContext& InContext);
	UE_API void OnCommit(const FSlateToolContext& InContext);
	UE_API void OnEnd(const FSlateToolContext& InContext);
	UE_API int32 OnPaint(const FSlateToolPaintArgs& InArgs) const;
	UE_API EMouseCursor::Type OnCursorQuery() const;

private:
	/** Sets the canvas' erase mask to the area of the preview scene's shapes */
	void UpdateEraseMask(const FSlateToolContext& InContext);

	/** Returns the ids of the primitives under the given area */
	TArray<FGuid> HitTestArea(const FSlateToolContext& InContext, const FEraseArea& InArea) const;

	/** Erases the area of the preview scene's shapes from the primitives under them */
	void Erase(const FSlateToolContext& InContext);

	/** Style the tool erases with */
	FEraserStyle Style;

	/** Tool that draws the eraser shape in the preview scene */
	FSlateTool ShapeTool;

	/** Id of the eraser being dragged, or invalid when not erasing */
	FGuid EraserId;
};

} // UE::Doodle

#undef UE_API
