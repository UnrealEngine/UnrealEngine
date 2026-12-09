// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenanceUI
{
/**
 * How the work an action records was performed, in the IPTC digital source type vocabulary.
 *
 * The vocabulary is IPTC's and independent of any provenance standard, so this module maps the provenance enums onto it
 * itself. The entries are named as in the C2PA standard's own copy of the vocabulary.
 */
enum class EDigitalSourceType : uint8
{
	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/digitalCreation */
	DigitalCreation,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/digitalCapture */
	DigitalCapture,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/computationalCapture */
	ComputationalCapture,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/algorithmicMedia */
	AlgorithmicMedia,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/trainedAlgorithmicMedia */
	TrainedAlgorithmicMedia,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/humanEdits */
	HumanEdits,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/algorithmicallyEnhanced */
	AlgorithmicallyEnhanced,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/compositeWithTrainedAlgorithmicMedia */
	CompositeWithTrainedAlgorithmicMedia,

	/** @see http://cv.iptc.org/newscodes/digitalsourcetype/compositeSynthetic */
	CompositeSynthetic,

	Count
};
}
