// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SWidget.h"

namespace UE::AssetProvenance { class IProvenanceReader; }

namespace UE::AssetProvenanceUI
{
/** Opens a modeless window above the editor that shows MakeProvenanceLineageWidget(InReader). */
ASSETPROVENANCEUI_API void OpenProvenanceLineageWindow(TAttribute<const AssetProvenance::IProvenanceReader*> InReader, const FText& InTitle);

/**
 * Returns a widget that displays the versions InReader describes, and lets the user navigate into the provenance of
 * their ingredients. What is shown is read when the widget is built and again on every navigation.
 * The widget keeps InReader. A null reader displays as no provenance.
 */
ASSETPROVENANCEUI_API TSharedRef<SWidget> MakeProvenanceLineageWidget(TAttribute<const AssetProvenance::IProvenanceReader*> InReader);
}
