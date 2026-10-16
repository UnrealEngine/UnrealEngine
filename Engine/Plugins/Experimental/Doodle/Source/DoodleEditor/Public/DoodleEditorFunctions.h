// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API DOODLEEDITOR_API

class FName;
class SWidget;
struct FUIAction;

namespace UE::Doodle
{

/** Gets the style set name of UE::Doodle::FEditorStyle */
UE_API FName GetEditorStyleName();

/** Makes the button that toggles a doodle overlay, as viewport toolbars show it. The action opens or closes the overlay and tells whether it is open. */
UE_API TSharedRef<SWidget> MakeToggleOverlayButton(const FUIAction& InAction);

} // UE::Doodle

#undef UE_API
