// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorFunctions.h"
#include "DoodleEditorStyle.h"

namespace UE::Doodle
{

FName GetEditorStyleName()
{
	return FEditorStyle::Get().GetStyleSetName();
}

} // UE::Doodle
