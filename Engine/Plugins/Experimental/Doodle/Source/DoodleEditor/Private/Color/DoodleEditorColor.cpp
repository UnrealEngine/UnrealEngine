// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorColor.h"

namespace UE::Doodle
{

FDoodleEditorColor FDoodleEditorColor::CreateColor(FLinearColor InColor)
{
	FDoodleEditorColor Color;
	Color.Id = FGuid::NewGuid();
	Color.Color = InColor;
	return Color;
}

FDoodleEditorColor::FDoodleEditorColor()
	: Id(FGuid::NewGuid())
{
}

} // UE::Doodle
