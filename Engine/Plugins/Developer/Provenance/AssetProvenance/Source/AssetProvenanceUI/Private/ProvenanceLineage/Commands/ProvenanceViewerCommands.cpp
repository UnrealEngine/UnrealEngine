// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Commands/ProvenanceViewerCommands.h"

#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "ProvenanceViewerCommands"

namespace UE::AssetProvenanceUI
{
FProvenanceViewerCommands::FProvenanceViewerCommands()
	: TCommands<FProvenanceViewerCommands>(
		TEXT("ProvenanceViewer"),
		LOCTEXT("ProvenanceViewerContext", "Provenance Viewer"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FProvenanceViewerCommands::RegisterCommands()
{
	UI_COMMAND(GoBack, "Back", "Show the previously viewed provenance.", EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Alt, EKeys::Left), FInputChord(EKeys::ThumbMouseButton));
	UI_COMMAND(GoForward, "Forward", "Show the provenance Back left.", EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Alt, EKeys::Right), FInputChord(EKeys::ThumbMouseButton2));
}
}

#undef LOCTEXT_NAMESPACE
