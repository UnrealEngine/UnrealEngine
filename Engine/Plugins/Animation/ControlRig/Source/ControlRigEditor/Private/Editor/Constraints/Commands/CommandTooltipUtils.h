// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;
class SToolTip;

namespace UE::ControlRigEditor
{
/**
 * Builds a documentation tooltip that shows InToolTipText together with InCommand's keyboard shortcut, deriving the
 * documentation excerpt link from the command's binding context and name. InCommand may be null (no shortcut is shown).
 */
TSharedRef<SToolTip> CreateToolTip(TAttribute<FText> InToolTipText, const TSharedPtr<FUICommandInfo>& InCommand);
}
