// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/LegacyEdModeInterfaces.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"

UTexture2D* ILegacyEdModeWidgetInterface::GetVertexTexture()
{
	return GEditor->DefaultBSPVertexTexture;
}
