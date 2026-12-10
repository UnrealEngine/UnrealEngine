// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundFrontendDocument.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexNumericMetadata.h"

#if WITH_EDITORONLY_DATA

#define LOCTEXT_NAMESPACE "MetasoundVertexNumericMetadataTests"

namespace Metasound::Test::VertexNumericMetadata
{
	FVertexNumericMetadata MakeUnitsOnlyMetadata()
	{
		FVertexNumericMetadata Metadata;
		Metadata.Unit = ENumericUnit::Seconds;
		return Metadata;
	}

	METASOUND_PARAM(Unannotated, "Unannotated", "A parameter without numeric UI metadata.");
	METASOUND_PARAM(Frequency, "Frequency", "A frequency.", NumericUI::FrequencyHz(20.0, 20000.0));
	METASOUND_PARAM(IndexedFrequency, "Frequency {0}", "Frequency for channel {0}.", NumericUI::FrequencyHz(20.0, 20000.0));
	METASOUND_PARAM(UnitsOnly, "Time", "A time without a suggested interval.", MakeUnitsOnlyMetadata());

	DECLARE_METASOUND_PARAM(, ExportedFrequency);
	DEFINE_METASOUND_PARAM(ExportedFrequency, "Exported Frequency", "An externally declared parameter.", NumericUI::FrequencyHz(40.0, 16000.0));
	DECLARE_METASOUND_PARAM(, ExportedUnannotated);
	DEFINE_METASOUND_PARAM(ExportedUnannotated, "Exported Unannotated", "An externally declared parameter without hints.");
}

TEST_CLASS_WITH_TAGS(
	MetasoundVertexNumericMetadataTests,
	"Audio.Metasound.Vertex.NumericMetadata",
	"[MustPass]")
{
	TEST_METHOD(NumericUIRemainsOptional)
	{
		using namespace Metasound;
		using namespace Metasound::Test::VertexNumericMetadata;

		const FDataVertexMetadata Empty;
		const FDataVertexMetadata LegacyBasic{ FText::GetEmpty(), FText::GetEmpty() };
		const FDataVertexMetadata LegacyAdvanced{ FText::GetEmpty(), FText::GetEmpty(), true };
		const FDataVertexMetadata& UnannotatedMetadata = METASOUND_GET_PARAM_METADATA(Unannotated);
		const FDataVertexMetadata& ExportedMetadata = METASOUND_GET_PARAM_METADATA(ExportedUnannotated);

		ASSERT_THAT(IsFalse(Empty.NumericUI.IsSet(), TEXT("Default metadata has no numeric UI")));
		ASSERT_THAT(IsFalse(LegacyBasic.NumericUI.IsSet(), TEXT("Legacy basic metadata has no numeric UI")));
		ASSERT_THAT(IsFalse(LegacyAdvanced.NumericUI.IsSet(), TEXT("Legacy advanced metadata has no numeric UI")));
		ASSERT_THAT(IsTrue(LegacyAdvanced.bIsAdvancedDisplay, TEXT("Legacy advanced metadata is advanced")));
		ASSERT_THAT(IsFalse(UnannotatedMetadata.NumericUI.IsSet(), TEXT("Unannotated param has no numeric UI")));
		ASSERT_THAT(IsFalse(ExportedMetadata.NumericUI.IsSet(), TEXT("Exported unannotated param has no numeric UI")));
		ASSERT_THAT(IsFalse(FDataVertexMetadata::EmptyBasic.NumericUI.IsSet(), TEXT("EmptyBasic has no numeric UI")));
		ASSERT_THAT(IsFalse(FDataVertexMetadata::EmptyAdvanced.NumericUI.IsSet(), TEXT("EmptyAdvanced has no numeric UI")));

		const FVertexNumericMetadata DefaultHints;
		ASSERT_THAT(IsFalse(DefaultHints.UIRange.IsSet(), TEXT("Default hints have no UI range")));
		ASSERT_THAT(IsTrue(DefaultHints.Unit == ENumericUnit::Unspecified, TEXT("Default unit is Unspecified")));
		ASSERT_THAT(IsTrue(DefaultHints.Scale == ENumericScale::Linear, TEXT("Default scale is Linear")));
		ASSERT_THAT(IsTrue(DefaultHints.Exponent == 1.0, TEXT("Default exponent is 1")));

		const FDataVertexMetadata& UnitsOnlyMetadata = METASOUND_GET_PARAM_METADATA(UnitsOnly);
		ASSERT_THAT(IsTrue(UnitsOnlyMetadata.NumericUI.IsSet(), TEXT("Units-only param has numeric UI")));
		ASSERT_THAT(IsFalse(UnitsOnlyMetadata.NumericUI->UIRange.IsSet(), TEXT("Units-only param has no UI range")));
		ASSERT_THAT(IsTrue(UnitsOnlyMetadata.NumericUI->Unit == ENumericUnit::Seconds, TEXT("Units-only param keeps unit")));
	}

	TEST_METHOD(HelpersKeepUnitsAndScalingIndependent)
	{
		using namespace Metasound;

		const FVertexNumericMetadata Frequency = NumericUI::FrequencyHz(20.0, 20000.0);
		ASSERT_THAT(IsTrue(Frequency.UIRange.IsSet(), TEXT("Frequency has a UI range")));
		ASSERT_THAT(IsTrue(Frequency.UIRange->Min == 20.0, TEXT("Frequency min")));
		ASSERT_THAT(IsTrue(Frequency.UIRange->Max == 20000.0, TEXT("Frequency max")));
		ASSERT_THAT(IsTrue(Frequency.Unit == ENumericUnit::Hertz, TEXT("Frequency unit")));
		ASSERT_THAT(IsTrue(Frequency.Scale == ENumericScale::Logarithmic, TEXT("Frequency scale")));

		const FVertexNumericMetadata Duration = NumericUI::DurationSeconds(0.0, 10.0, ENumericScale::Power, 3.0);
		ASSERT_THAT(IsTrue(Duration.UIRange.IsSet(), TEXT("Duration has a UI range")));
		ASSERT_THAT(IsTrue(Duration.UIRange->Min == 0.0, TEXT("Duration min")));
		ASSERT_THAT(IsTrue(Duration.UIRange->Max == 10.0, TEXT("Duration max")));
		ASSERT_THAT(IsTrue(Duration.Unit == ENumericUnit::Seconds, TEXT("Duration unit")));
		ASSERT_THAT(IsTrue(Duration.Scale == ENumericScale::Power, TEXT("Duration scale")));
		ASSERT_THAT(IsTrue(Duration.Exponent == 3.0, TEXT("Duration exponent")));

		const FVertexNumericMetadata Decibels = NumericUI::Decibels(-60.0, 12.0);
		ASSERT_THAT(IsTrue(Decibels.UIRange.IsSet(), TEXT("Decibels has a UI range")));
		ASSERT_THAT(IsTrue(Decibels.UIRange->Min == -60.0, TEXT("Decibels min")));
		ASSERT_THAT(IsTrue(Decibels.UIRange->Max == 12.0, TEXT("Decibels max")));
		ASSERT_THAT(IsTrue(Decibels.Unit == ENumericUnit::Decibels, TEXT("Decibels unit")));
		ASSERT_THAT(IsTrue(Decibels.Scale == ENumericScale::Linear, TEXT("Decibels scale")));

		const FVertexNumericMetadata Semitones = NumericUI::Semitones(-24.0, 24.0);
		ASSERT_THAT(IsTrue(Semitones.Unit == ENumericUnit::Semitones, TEXT("Semitones unit")));
		ASSERT_THAT(IsTrue(Semitones.Scale == ENumericScale::Linear, TEXT("Semitones scale")));

		const FVertexNumericMetadata Ratio = NumericUI::Ratio(0.0, 1.0);
		ASSERT_THAT(IsTrue(Ratio.Unit == ENumericUnit::Ratio, TEXT("Ratio unit")));
		ASSERT_THAT(IsTrue(Ratio.Scale == ENumericScale::Linear, TEXT("Ratio scale")));

		const FVertexNumericMetadata IntegerRange = NumericUI::Range(-2147483648.0, 2147483647.0);
		ASSERT_THAT(IsTrue(IntegerRange.UIRange.IsSet(), TEXT("Integer range has a UI range")));
		ASSERT_THAT(IsTrue(IntegerRange.UIRange->Min == static_cast<double>(MIN_int32), TEXT("Integer range min")));
		ASSERT_THAT(IsTrue(IntegerRange.UIRange->Max == static_cast<double>(MAX_int32), TEXT("Integer range max")));
		ASSERT_THAT(IsTrue(IntegerRange.Unit == ENumericUnit::Unspecified, TEXT("Integer range unit")));
	}

	TEST_METHOD(ParameterMetadataGettersPreserveNumericUIAnnotations)
	{
		using namespace Metasound;
		using namespace Metasound::Test::VertexNumericMetadata;

		const FDataVertexMetadata& Basic = METASOUND_GET_PARAM_METADATA(Frequency);
		const FDataVertexMetadata& Advanced = METASOUND_GET_PARAM_METADATA_ADVANCED(Frequency);
		const TInputDataVertex<float> BasicVertex(METASOUND_GET_PARAM_NAME_AND_METADATA(Frequency), 440.0f);
		const TInputDataVertex<float> AdvancedVertex(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Frequency), 440.0f);
		const TInputDataVertex<float> IndexedVertex(METASOUND_GET_PARAM_NAME_WITH_INDEX_AND_METADATA(IndexedFrequency, 2), 440.0f);
		const FDataVertexMetadata& Exported = METASOUND_GET_PARAM_METADATA(ExportedFrequency);

		for (const FDataVertexMetadata* Metadata : { &Basic, &Advanced, &BasicVertex.Metadata, &AdvancedVertex.Metadata, &IndexedVertex.Metadata })
		{
			ASSERT_THAT(IsTrue(Metadata->NumericUI.IsSet(), TEXT("Metadata has numeric UI")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->UIRange.IsSet(), TEXT("Metadata has a UI range")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->UIRange->Min == 20.0, TEXT("Min")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->UIRange->Max == 20000.0, TEXT("Max")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->Unit == ENumericUnit::Hertz, TEXT("Unit")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->Scale == ENumericScale::Logarithmic, TEXT("Scale")));
		}
		ASSERT_THAT(IsFalse(Basic.bIsAdvancedDisplay, TEXT("Basic metadata is not advanced")));
		ASSERT_THAT(IsTrue(Advanced.bIsAdvancedDisplay, TEXT("Advanced metadata is advanced")));
		ASSERT_THAT(IsTrue(AdvancedVertex.Metadata.bIsAdvancedDisplay, TEXT("Advanced vertex metadata is advanced")));
		ASSERT_THAT(IsTrue(IndexedVertex.VertexName == FName(TEXT("Frequency 2")), TEXT("Indexed vertex name")));

		ASSERT_THAT(IsTrue(Exported.NumericUI.IsSet(), TEXT("Exported param has numeric UI")));
		ASSERT_THAT(IsTrue(Exported.NumericUI->UIRange.IsSet(), TEXT("Exported param has a UI range")));
		ASSERT_THAT(IsTrue(Exported.NumericUI->UIRange->Min == 40.0, TEXT("Exported min")));
		ASSERT_THAT(IsTrue(Exported.NumericUI->UIRange->Max == 16000.0, TEXT("Exported max")));

#if WITH_EDITOR
		ASSERT_THAT(IsTrue(Basic.DisplayName.ToString() == TEXT("Frequency"), TEXT("Display name")));
		ASSERT_THAT(IsTrue(Basic.Description.ToString() == TEXT("A frequency."), TEXT("Description")));
		ASSERT_THAT(IsTrue(IndexedVertex.Metadata.Description.ToString() == TEXT("Frequency for channel 2."), TEXT("Indexed description")));
#endif // WITH_EDITOR
	}

	TEST_METHOD(ParameterMetadataSupportsConstructionSiteReplacement)
	{
		using namespace Metasound;
		using namespace Metasound::Test::VertexNumericMetadata;

		const FVertexNumericMetadata Override = NumericUI::DurationSeconds(0.0, 5.0, ENumericScale::Power, 2.0);
		const FDataVertexMetadata& Basic = METASOUND_GET_PARAM_METADATA(Frequency, Override);
		const FDataVertexMetadata& Advanced = METASOUND_GET_PARAM_METADATA_ADVANCED(Frequency, Override);
		const TInputDataVertex<float> Vertex(METASOUND_GET_PARAM_NAME_AND_METADATA(Frequency, Override), 1.0f);
		const TInputDataVertex<float> AdvancedVertex(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Frequency, Override), 1.0f);
		const TInputDataVertex<float> IndexedVertex(METASOUND_GET_PARAM_NAME_WITH_INDEX_AND_METADATA(IndexedFrequency, 3, Override), 1.0f);

		for (const FDataVertexMetadata* Metadata : { &Basic, &Advanced, &Vertex.Metadata, &AdvancedVertex.Metadata, &IndexedVertex.Metadata })
		{
			ASSERT_THAT(IsTrue(Metadata->NumericUI.IsSet(), TEXT("Metadata has numeric UI")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->UIRange.IsSet(), TEXT("Metadata has a UI range")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->UIRange->Min == 0.0, TEXT("Overridden min")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->UIRange->Max == 5.0, TEXT("Overridden max")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->Unit == ENumericUnit::Seconds, TEXT("Overridden unit")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->Scale == ENumericScale::Power, TEXT("Overridden scale")));
			ASSERT_THAT(IsTrue(Metadata->NumericUI->Exponent == 2.0, TEXT("Overridden exponent")));
		}
		ASSERT_THAT(IsTrue(Advanced.bIsAdvancedDisplay, TEXT("Advanced metadata is advanced")));
		ASSERT_THAT(IsTrue(AdvancedVertex.Metadata.bIsAdvancedDisplay, TEXT("Advanced vertex metadata is advanced")));

		const FDataVertexMetadata& Removed = METASOUND_GET_PARAM_METADATA(Frequency, TOptional<FVertexNumericMetadata>{});
		ASSERT_THAT(IsFalse(Removed.NumericUI.IsSet(), TEXT("Override with an unset optional removes numeric UI")));

		const FDataVertexMetadata& Original = METASOUND_GET_PARAM_METADATA(Frequency);
		ASSERT_THAT(IsTrue(Original.NumericUI.IsSet(), TEXT("Original param still has numeric UI")));
		ASSERT_THAT(IsTrue(Original.NumericUI->Unit == ENumericUnit::Hertz, TEXT("Original param keeps unit")));
	}

	TEST_METHOD(RemovedAnnotationsLeaveLiteralsAndNamesIntact)
	{
		using namespace Metasound;
		using namespace Metasound::Test::VertexNumericMetadata;

		const TOptional<FVertexNumericMetadata> NoNumericUI;
		const TInputDataVertex<float> Vertex(
			METASOUND_GET_PARAM_NAME_AND_METADATA(Frequency, NoNumericUI), -100.0f);
		const TInputDataVertex<float> ExportedVertex(
			METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(ExportedFrequency, NoNumericUI), -200.0f);
		const TInputDataVertex<float> IndexedVertex(
			METASOUND_GET_PARAM_NAME_WITH_INDEX_AND_METADATA(IndexedFrequency, 4, NoNumericUI), -300.0f);

		ASSERT_THAT(IsFalse(Vertex.Metadata.NumericUI.IsSet(), TEXT("Vertex has no numeric UI")));
		ASSERT_THAT(IsFalse(ExportedVertex.Metadata.NumericUI.IsSet(), TEXT("Exported vertex has no numeric UI")));
		ASSERT_THAT(IsFalse(IndexedVertex.Metadata.NumericUI.IsSet(), TEXT("Indexed vertex has no numeric UI")));
		ASSERT_THAT(IsTrue(ExportedVertex.Metadata.bIsAdvancedDisplay, TEXT("Exported vertex stays advanced")));
		ASSERT_THAT(IsTrue(Vertex.GetDefaultLiteral().Value.Get<float>() == -100.0f, TEXT("Vertex literal")));
		ASSERT_THAT(IsTrue(ExportedVertex.GetDefaultLiteral().Value.Get<float>() == -200.0f, TEXT("Exported vertex literal")));
		ASSERT_THAT(IsTrue(IndexedVertex.GetDefaultLiteral().Value.Get<float>() == -300.0f, TEXT("Indexed vertex literal")));
		ASSERT_THAT(IsTrue(IndexedVertex.VertexName == FName(TEXT("Frequency 4")), TEXT("Indexed vertex name")));
	}

	TEST_METHOD(NumericUIDoesNotConstrainVertexLiteralsOrIdentity)
	{
		using namespace Metasound;
		using namespace Metasound::Test::VertexNumericMetadata;

		const TInputDataVertex<float> Annotated(METASOUND_GET_PARAM_NAME_AND_METADATA(Frequency), -100.0f);
		const TInputDataVertex<float> UnannotatedVertex(METASOUND_GET_PARAM_NAME(Frequency), FDataVertexMetadata{}, -100.0f);
		ASSERT_THAT(IsTrue(Annotated.GetDefaultLiteral().Value.Get<float>() == -100.0f, TEXT("Default literal outside UI range is kept")));
		ASSERT_THAT(IsTrue(Annotated == UnannotatedVertex, TEXT("Numeric UI does not affect vertex identity")));

		const TInputDataVertex<int32> IntegerVertex(
			METASOUND_GET_PARAM_NAME_AND_METADATA(Frequency, NumericUI::Range(0.0, 10.0)), 100);
		ASSERT_THAT(IsTrue(IntegerVertex.GetDefaultLiteral().Value.Get<int32>() == 100, TEXT("Integer default outside UI range is kept")));

		const FClassInterface ClassInterface = CreateClassInterface(Annotated);
		const FVertexInterface Interface = ClassInterface.CreateVertexInterface();
		const FInputDataVertex* Input = Interface.GetInputInterface().Find(Annotated.VertexName);
		ASSERT_THAT(IsNotNull(Input));
		ASSERT_THAT(IsTrue(Input->GetDefaultLiteral().Value.Get<float>() == -100.0f, TEXT("Interface default literal")));
		ASSERT_THAT(IsTrue(Input->Metadata.NumericUI.IsSet(), TEXT("Interface input has numeric UI")));
		ASSERT_THAT(IsTrue(Input->Metadata.NumericUI->UIRange.IsSet(), TEXT("Interface input has a UI range")));
		ASSERT_THAT(IsTrue(Input->Metadata.NumericUI->UIRange->Min == 20.0, TEXT("Interface input min")));
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
