// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Plugin name and virtual shader paths of the Character Creation Tools. They are string literal macros because
 * IMPLEMENT_GLOBAL_SHADER wraps its source filename in TEXT(), so the path must be a compile-time literal that can be
 * concatenated: IMPLEMENT_GLOBAL_SHADER(FMyCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "MyCS.usf", "MainCS", SF_Compute).
 * The module maps CHARACTER_EDIT_TOOLS_SHADER_ROOT to the plugin's Shaders folder at startup.
 */
#define CHARACTER_EDIT_TOOLS_PLUGIN_NAME "CharacterCreationTools"
#define CHARACTER_EDIT_TOOLS_SHADER_ROOT "/Plugin/" CHARACTER_EDIT_TOOLS_PLUGIN_NAME
#define CHARACTER_TATTOO_BUILDER_SHADER_DIR CHARACTER_EDIT_TOOLS_SHADER_ROOT "/Private/TattooBuilder/"
