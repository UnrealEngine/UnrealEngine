// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

namespace UE::Doodle
{

/** Name of the toolbox toolbar (UToolMenu) */
inline static const FLazyName ToolboxName("DoodleToolbox");

/** Name of the tools section in the toolbox */
inline static const FLazyName ToolsSectionName("Tools");

/** Name of the style section in the toolbox */
inline static const FLazyName StyleSectionName("Style");

/** Name of the misc section in the toolbox */
inline static const FLazyName MiscSectionName("Misc");

/** Name of the exit section in the toolbox */
inline static const FLazyName ExitSectionName("Exit");

/** Tool subsections */
inline static const FLazyName FreeDrawToolsSectionName("FreeDrawTools");
inline static const FLazyName FreeDrawSettingsSectionName("FreeDrawSettings");
inline static const FLazyName LineDrawToolsSectionName("LineDrawTools");
inline static const FLazyName LineDrawSettingsSectionName("LineDrawSettings");
inline static const FLazyName ShapeDrawToolsSectionName("ShapeDrawTools");
inline static const FLazyName ShapeDrawSettingsSectionName("ShapeDrawSettings");

/** Brush Style subsections */
inline static const FLazyName BrushSizesSectionName("BrushSizes");

} // UE::Doodle
