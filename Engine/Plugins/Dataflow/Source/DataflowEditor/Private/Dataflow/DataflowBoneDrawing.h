// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

class FMenuBuilder;
class FUICommandList;

/**
 * Viewport menu entries and commands editing UDataflowEditorOptions::BoneDrawSettings,
 * the bones drawing settings shared by all the Dataflow viewports (construction and simulation).
 */
namespace UE::Dataflow::BoneDrawing
{
	/** Add the Bones toggle and the Bone Drawing submenu, mirroring the Persona viewports */
	void ExtendMenu(FMenuBuilder& MenuBuilder);

	/** Map the bones drawing commands: Bones toggle (Shift+B), draw modes and multi-color */
	void BindCommands(FUICommandList& CommandList);
}
