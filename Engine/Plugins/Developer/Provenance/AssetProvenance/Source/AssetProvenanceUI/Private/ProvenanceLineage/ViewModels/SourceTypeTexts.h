// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Provenance/Data/Generic/SourceTypes/ECreationSourceType.h"
#include "Provenance/Data/Generic/SourceTypes/EGenerativeEditType.h"
#include "Provenance/Data/Generic/SourceTypes/EHumanEditType.h"

namespace UE::AssetProvenanceUI
{
/** How the work of an action was performed, as the lineage displays it. */
struct FSourceTypeTexts
{
	/** The readable name of the enum value, e.g. "Altered existing content". */
	FText Name;

	/** A description, then the digital source type's name and IRI. */
	FText Tooltip;
};

FSourceTypeTexts MakeSourceTypeTexts(AssetProvenance::ECreationSourceType InSourceType);
FSourceTypeTexts MakeSourceTypeTexts(AssetProvenance::EHumanEditType InEditType);
FSourceTypeTexts MakeSourceTypeTexts(AssetProvenance::EGenerativeEditType InEditType);

/** For a creation by AI, which records no source type value. Its digital source type is TrainedAlgorithmicMedia. */
FSourceTypeTexts MakeAICreationSourceTypeTexts();
}
