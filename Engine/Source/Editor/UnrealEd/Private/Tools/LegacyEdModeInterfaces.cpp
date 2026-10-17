// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/LegacyEdModeInterfaces.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"

UTexture2D* ILegacyEdModeWidgetInterface::GetVertexTexture()
{
	return GEditor->DefaultBSPVertexTexture;
}
