// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/** 
 *  Provides the basic building blocks for taking a relative path and converting it to the style appropriate pathing to set style images, borders, fonts, etc
 *  Note that the macros assume the class they are used inside of inherits from FStyle.
 *  If your class contains an FStyle or derived type as a variable instead, use #define RootToContentDir StyleSetVariableName->RootToContentDir
 *		and #undef RootToContentDir inside the compilation unit (see StarshipCoreStyle.cpp as an example)
 */

#pragma once

#define IMAGE_BRUSH( RelativePath, ... ) FSlateImageBrush( RootToContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )
#define BOX_BRUSH( RelativePath, ... ) FSlateBoxBrush( RootToContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )
#define BORDER_BRUSH( RelativePath, ... ) FSlateBorderBrush( RootToContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )

#define IMAGE_BRUSH_SVG( RelativePath, ... ) FSlateVectorImageBrush(RootToContentDir(RelativePath, TEXT(".svg")), __VA_ARGS__)
#define BOX_BRUSH_SVG( RelativePath, ... ) FSlateVectorBoxBrush(RootToContentDir(RelativePath, TEXT(".svg")), __VA_ARGS__)
#define BORDER_BRUSH_SVG( RelativePath, ... ) FSlateVectorBorderBrush(RootToContentDir(RelativePath, TEXT(".svg")), __VA_ARGS__)

#define CORE_IMAGE_BRUSH( RelativePath, ... ) FSlateImageBrush( RootToCoreContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )
#define CORE_BOX_BRUSH( RelativePath, ... ) FSlateBoxBrush( RootToCoreContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )
#define CORE_BORDER_BRUSH( RelativePath, ... ) FSlateBorderBrush( RootToCoreContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )

#define CORE_IMAGE_BRUSH_SVG( RelativePath, ... ) FSlateVectorImageBrush(RootToCoreContentDir(RelativePath, TEXT(".svg")), __VA_ARGS__)
#define CORE_BOX_BRUSH_SVG( RelativePath, ... ) FSlateVectorBoxBrush(RootToCoreContentDir(RelativePath, TEXT(".svg")), __VA_ARGS__)
#define CORE_BORDER_BRUSH_SVG( RelativePath, ... ) FSlateVectorBorderBrush(RootToCoreContentDir(RelativePath, TEXT(".svg")), __VA_ARGS__)

#define IMAGE_PLUGIN_BRUSH( RelativePath, ... ) FSlateImageBrush( RootToPluginContentDir( RelativePath, TEXT( ".png" ) ), __VA_ARGS__ )
#define BOX_PLUGIN_BRUSH( RelativePath, ... ) FSlateBoxBrush( RootToPluginContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )
#define BORDER_PLUGIN_BRUSH( RelativePath, ... ) FSlateBorderBrush( RootToPluginContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )

#define IMAGE_PLUGIN_BRUSH_SVG( RelativePath, ... ) FSlateVectorImageBrush( RootToPluginContentDir( RelativePath, TEXT( ".svg" )  ), __VA_ARGS__ )
#define BOX_PLUGIN_BRUSH_SVG( RelativePath, ... ) FSlateVectorBoxBrush( RootToPluginContentDir( RelativePath, TEXT( ".svg" ) ), __VA_ARGS__)
#define BORDER_PLUGIN_BRUSH_SVG( RelativePath, ... ) FSlateVectorBorderBrush( RootToPluginContentDir( RelativePath, TEXT( ".svg" ) ), __VA_ARGS__)

#define DEFAULT_FONT(...) FCoreStyle::GetDefaultFontStyle(__VA_ARGS__)
#define REGULAR_ICON_FONT(...) FCoreStyle::GetRegularIconFontStyle(__VA_ARGS__)