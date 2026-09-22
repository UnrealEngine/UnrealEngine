// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

#define UE_API DOODLEEDITOR_API

class FName;

namespace UE::Doodle
{

/** Gets the style set name of UE::Doodle::FEditorStyle */
UE_API FName GetEditorStyleName();

} // UE::Doodle

#undef UE_API
