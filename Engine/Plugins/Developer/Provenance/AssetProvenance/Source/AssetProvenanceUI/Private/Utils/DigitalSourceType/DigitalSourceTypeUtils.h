// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Provenance/Data/Generic/SourceTypes/ECreationSourceType.h"
#include "Provenance/Data/Generic/SourceTypes/EGenerativeEditType.h"
#include "Provenance/Data/Generic/SourceTypes/EHumanEditType.h"
#include "Utils/DigitalSourceType/EDigitalSourceType.h"

/**
 * Maps the provenance enums onto the IPTC digital source types.
 *
 * Kept here rather than asked of a provenance standard because the vocabulary is IPTC's and independent of any standard.
 * The mapping matches what the C2PA standard writes into a manifest.
 */
namespace UE::AssetProvenanceUI::DigitalSourceTypeUtils
{
EDigitalSourceType ToDigitalSourceType(AssetProvenance::ECreationSourceType InSourceType);
EDigitalSourceType ToDigitalSourceType(AssetProvenance::EHumanEditType InEditType);
EDigitalSourceType ToDigitalSourceType(AssetProvenance::EGenerativeEditType InEditType);

/** Returns the name of InSourceType, e.g. "TrainedAlgorithmicMedia". */
FStringView GetName(EDigitalSourceType InSourceType);

/** Returns the IPTC IRI that identifies InSourceType. */
FStringView GetIri(EDigitalSourceType InSourceType);
}
