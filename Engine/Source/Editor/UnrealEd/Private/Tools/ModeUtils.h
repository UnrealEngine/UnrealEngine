// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::Editor::ModeUtils
{
	/**
	 * Value of the Editor.ModesAllowNonActorSelectionByDefault CVar. Here so it can be used
	 *  by both UEdMode and FEdMode.
	 */
	bool AllowNonActorSelectionByDefault();
}
