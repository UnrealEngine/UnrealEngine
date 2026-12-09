// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ViewModels/SourceTypeTexts.h"

#include "Internationalization/Internationalization.h"
#include "Misc/AssertionMacros.h"
#include "Utils/DigitalSourceType/DigitalSourceTypeUtils.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI::SourceTypeTextsDetail
{
static FSourceTypeTexts MakeTexts(FText InName, const FText& InDescription, EDigitalSourceType InDigitalSourceType)
{
	const FText DigitalSourceTypeName = FText::FromStringView(DigitalSourceTypeUtils::GetName(InDigitalSourceType));
	const FText Iri = FText::FromStringView(DigitalSourceTypeUtils::GetIri(InDigitalSourceType));
	const FText Tooltip = FText::Format(LOCTEXT("SourceTypeTooltip", "{0}\n\n{1}\n{2}"), InDescription, DigitalSourceTypeName, Iri);
	return FSourceTypeTexts{ MoveTemp(InName), Tooltip };
}
}

namespace UE::AssetProvenanceUI
{
FSourceTypeTexts MakeSourceTypeTexts(AssetProvenance::ECreationSourceType InSourceType)
{
	using namespace AssetProvenance;
	using namespace SourceTypeTextsDetail;

	const EDigitalSourceType DigitalSourceType = DigitalSourceTypeUtils::ToDigitalSourceType(InSourceType);

	static_assert(static_cast<int32>(ECreationSourceType::Count) == 4, "Name and describe the new creation source type.");
	switch (InSourceType)
	{
	case ECreationSourceType::Human:
		return MakeTexts(
			LOCTEXT("Human", "Human"),
			LOCTEXT("HumanDescription", "A person created the content using non-generative tools."),
			DigitalSourceType
			);
	case ECreationSourceType::DigitalCapture:
		return MakeTexts(
			LOCTEXT("DigitalCapture", "Digital capture"),
			LOCTEXT("DigitalCaptureDescription", "The content was sampled from real life by a digital capture device, such as a camera."),
			DigitalSourceType
			);
	case ECreationSourceType::ComputationalCapture:
		return MakeTexts(
			LOCTEXT("ComputationalCapture", "Computational capture"),
			LOCTEXT("ComputationalCaptureDescription", "Several captures from real life were merged into one, such as by HDR processing."),
			DigitalSourceType
			);
	case ECreationSourceType::PureAlgorithmicMedia:
		return MakeTexts(
			LOCTEXT("PureAlgorithmicMedia", "Pure algorithmic media"),
			LOCTEXT("PureAlgorithmicMediaDescription", "An algorithm created the content without training data, such as from a formula."),
			DigitalSourceType
			);
	default:
		checkNoEntry();
		return FSourceTypeTexts();
	}
}

FSourceTypeTexts MakeSourceTypeTexts(AssetProvenance::EHumanEditType InEditType)
{
	using namespace AssetProvenance;
	using namespace SourceTypeTextsDetail;

	const EDigitalSourceType DigitalSourceType = DigitalSourceTypeUtils::ToDigitalSourceType(InEditType);

	static_assert(static_cast<int32>(EHumanEditType::Count) == 2, "Name and describe the new human edit type.");
	switch (InEditType)
	{
	case EHumanEditType::ManualTools:
		return MakeTexts(
			LOCTEXT("ManualTools", "Manual tools"),
			LOCTEXT("ManualToolsDescription", "A person changed the content using non-generative tools."),
			DigitalSourceType
			);
	case EHumanEditType::AlgorithmicPass:
		return MakeTexts(
			LOCTEXT("AlgorithmicPass", "Algorithmic pass"),
			LOCTEXT(
				"AlgorithmicPassDescription",
				"An algorithm set up by a person changed the content without changing what it shows, such as sharpening or noise reduction."
				),
			DigitalSourceType
			);
	default:
		checkNoEntry();
		return FSourceTypeTexts();
	}
}

FSourceTypeTexts MakeSourceTypeTexts(AssetProvenance::EGenerativeEditType InEditType)
{
	using namespace AssetProvenance;
	using namespace SourceTypeTextsDetail;

	const EDigitalSourceType DigitalSourceType = DigitalSourceTypeUtils::ToDigitalSourceType(InEditType);

	static_assert(static_cast<int32>(EGenerativeEditType::Count) == 3, "Name and describe the new generative edit type.");
	switch (InEditType)
	{
	case EGenerativeEditType::AlteredExistingContent:
		return MakeTexts(
			LOCTEXT("AlteredExistingContent", "Altered existing content"),
			LOCTEXT("AlteredExistingContentDescription", "A generative AI model altered existing content, such as by inpainting or outpainting."),
			DigitalSourceType
			);
	case EGenerativeEditType::RegeneratedWholeOutput:
		return MakeTexts(
			LOCTEXT("RegeneratedWholeOutput", "Regenerated whole output"),
			LOCTEXT(
				"RegeneratedWholeOutputDescription",
				"A generative AI model regenerated the whole content. Nothing of the previous version remains."
				),
			DigitalSourceType
			);
	case EGenerativeEditType::GeneratedCombinedElement:
		return MakeTexts(
			LOCTEXT("GeneratedCombinedElement", "Generated combined element"),
			LOCTEXT("GeneratedCombinedElementDescription", "A generative AI model generated an element that was combined into the content."),
			DigitalSourceType
			);
	default:
		checkNoEntry();
		return FSourceTypeTexts();
	}
}

FSourceTypeTexts MakeAICreationSourceTypeTexts()
{
	return SourceTypeTextsDetail::MakeTexts(
		LOCTEXT("GeneratedByAI", "Generated by AI"),
		LOCTEXT("GeneratedByAIDescription", "A generative AI model created the content."),
		EDigitalSourceType::TrainedAlgorithmicMedia
		);
}
}

#undef LOCTEXT_NAMESPACE
