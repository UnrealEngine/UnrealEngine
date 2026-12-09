// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/DigitalSourceType/DigitalSourceTypeUtils.h"

#include "Misc/AssertionMacros.h"

namespace UE::AssetProvenanceUI::DigitalSourceTypeUtils
{
EDigitalSourceType ToDigitalSourceType(AssetProvenance::ECreationSourceType InSourceType)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(ECreationSourceType::Count) == 4, "Map the new creation source type to a digital source type.");
	switch (InSourceType)
	{
	case ECreationSourceType::Human: return EDigitalSourceType::DigitalCreation;
	case ECreationSourceType::DigitalCapture: return EDigitalSourceType::DigitalCapture;
	case ECreationSourceType::ComputationalCapture: return EDigitalSourceType::ComputationalCapture;
	case ECreationSourceType::PureAlgorithmicMedia: return EDigitalSourceType::AlgorithmicMedia;
	default: checkNoEntry(); return EDigitalSourceType::DigitalCreation;
	}
}

EDigitalSourceType ToDigitalSourceType(AssetProvenance::EHumanEditType InEditType)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EHumanEditType::Count) == 2, "Map the new human edit type to a digital source type.");
	switch (InEditType)
	{
	case EHumanEditType::ManualTools: return EDigitalSourceType::HumanEdits;
	case EHumanEditType::AlgorithmicPass: return EDigitalSourceType::AlgorithmicallyEnhanced;
	default: checkNoEntry(); return EDigitalSourceType::HumanEdits;
	}
}

EDigitalSourceType ToDigitalSourceType(AssetProvenance::EGenerativeEditType InEditType)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EGenerativeEditType::Count) == 3, "Map the new generative edit type to a digital source type.");
	switch (InEditType)
	{
	case EGenerativeEditType::AlteredExistingContent: return EDigitalSourceType::CompositeWithTrainedAlgorithmicMedia;
	case EGenerativeEditType::RegeneratedWholeOutput: return EDigitalSourceType::TrainedAlgorithmicMedia;
	case EGenerativeEditType::GeneratedCombinedElement: return EDigitalSourceType::CompositeSynthetic;
	default: checkNoEntry(); return EDigitalSourceType::CompositeWithTrainedAlgorithmicMedia;
	}
}

FStringView GetName(EDigitalSourceType InSourceType)
{
	static_assert(static_cast<int32>(EDigitalSourceType::Count) == 9, "Name the new digital source type.");
	switch (InSourceType)
	{
	case EDigitalSourceType::DigitalCreation: return TEXTVIEW("DigitalCreation");
	case EDigitalSourceType::DigitalCapture: return TEXTVIEW("DigitalCapture");
	case EDigitalSourceType::ComputationalCapture: return TEXTVIEW("ComputationalCapture");
	case EDigitalSourceType::AlgorithmicMedia: return TEXTVIEW("AlgorithmicMedia");
	case EDigitalSourceType::TrainedAlgorithmicMedia: return TEXTVIEW("TrainedAlgorithmicMedia");
	case EDigitalSourceType::HumanEdits: return TEXTVIEW("HumanEdits");
	case EDigitalSourceType::AlgorithmicallyEnhanced: return TEXTVIEW("AlgorithmicallyEnhanced");
	case EDigitalSourceType::CompositeWithTrainedAlgorithmicMedia: return TEXTVIEW("CompositeWithTrainedAlgorithmicMedia");
	case EDigitalSourceType::CompositeSynthetic: return TEXTVIEW("CompositeSynthetic");
	default: checkNoEntry(); return FStringView();
	}
}

FStringView GetIri(EDigitalSourceType InSourceType)
{
	static_assert(static_cast<int32>(EDigitalSourceType::Count) == 9, "Give the new digital source type its IRI. Look it up rather than guessing.");
	switch (InSourceType)
	{
	case EDigitalSourceType::DigitalCreation:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/digitalCreation");
	case EDigitalSourceType::DigitalCapture:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/digitalCapture");
	case EDigitalSourceType::ComputationalCapture:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/computationalCapture");
	case EDigitalSourceType::AlgorithmicMedia:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/algorithmicMedia");
	case EDigitalSourceType::TrainedAlgorithmicMedia:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/trainedAlgorithmicMedia");
	case EDigitalSourceType::HumanEdits:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/humanEdits");
	case EDigitalSourceType::AlgorithmicallyEnhanced:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/algorithmicallyEnhanced");
	case EDigitalSourceType::CompositeWithTrainedAlgorithmicMedia:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/compositeWithTrainedAlgorithmicMedia");
	case EDigitalSourceType::CompositeSynthetic:
		return TEXTVIEW("http://cv.iptc.org/newscodes/digitalsourcetype/compositeSynthetic");
	default:
		checkNoEntry();
		return FStringView();
	}
}
}
