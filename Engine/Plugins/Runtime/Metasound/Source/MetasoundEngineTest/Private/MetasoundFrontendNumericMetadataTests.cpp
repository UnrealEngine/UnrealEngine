// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexNumericMetadata.h"
#include "Modules/ModuleManager.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/UnrealType.h"

#if WITH_EDITORONLY_DATA

#define LOCTEXT_NAMESPACE "MetasoundFrontendNumericMetadataTests"

namespace Metasound::Test::FrontendNumericMetadata
{
	FVertexNumericMetadata MakeUnitsOnlyMetadata()
	{
		FVertexNumericMetadata Metadata;
		Metadata.Unit = ENumericUnit::Seconds;
		return Metadata;
	}

	// Saves and loads through the reflected struct serializer, as a MetaSound asset would be.
	bool RoundTripMetadata(const FMetasoundFrontendVertexMetadata& InMetadata, FMetasoundFrontendVertexMetadata& OutMetadata, bool bFilterEditorOnly = false)
	{
		FMetasoundFrontendVertexMetadata Source = InMetadata;

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, true);
		FObjectAndNameAsStringProxyArchive SaveArchive(Writer, false);
		SaveArchive.SetFilterEditorOnly(bFilterEditorOnly);
		FMetasoundFrontendVertexMetadata::StaticStruct()->SerializeItem(SaveArchive, &Source, nullptr);
		if (SaveArchive.IsError())
		{
			return false;
		}

		OutMetadata = FMetasoundFrontendVertexMetadata{};
		FMemoryReader Reader(Bytes, true);
		FObjectAndNameAsStringProxyArchive LoadArchive(Reader, false);
		LoadArchive.SetFilterEditorOnly(bFilterEditorOnly);
		FMetasoundFrontendVertexMetadata::StaticStruct()->SerializeItem(LoadArchive, &OutMetadata, nullptr);
		return !LoadArchive.IsError();
	}

	METASOUND_PARAM(Unannotated, "Unannotated", "A parameter without numeric UI metadata.");
	METASOUND_PARAM(Frequency, "Frequency", "A frequency.", NumericUI::FrequencyHz(20.0, 20000.0));
}

TEST_CLASS_WITH_TAGS(
	MetasoundFrontendNumericMetadataTests,
	"Audio.Metasound.Frontend.NumericMetadata",
	"[MustPass]")
{
	TEST_METHOD(NativeInputAnnotationsPropagateToFrontendClassMetadata)
	{
		using namespace Metasound;
		using namespace Metasound::Test::FrontendNumericMetadata;

		const FClassInterface NativeClassInterface = CreateClassInterface(
			TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(Frequency), -100.0f),
			TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(Unannotated), 0.0f));
		const FVertexInterface NativeInterface = NativeClassInterface.CreateVertexInterface();
		const FMetasoundFrontendClassInterface Interface = FMetasoundFrontendClassInterface::GenerateClassInterface(NativeInterface);
		ASSERT_THAT(IsTrue(2 == Interface.Inputs.Num(), TEXT("Interface.Inputs.Num() == 2")));

		const FMetasoundFrontendClassInput& Annotated = Interface.Inputs[0];
		ASSERT_THAT(IsTrue(Annotated.Name == METASOUND_GET_PARAM_NAME(Frequency), TEXT("Annotated input keeps its name")));
		const TOptional<FVertexNumericMetadata>& Hints = Annotated.Metadata.NumericUI;
		ASSERT_THAT(IsTrue(Hints.IsSet(), TEXT("Annotated input has numeric UI metadata")));
		ASSERT_THAT(IsTrue(Hints->UIRange.IsSet(), TEXT("Annotated input has a UI range")));
		ASSERT_THAT(IsTrue(20.0 == Hints->UIRange->Min, TEXT("Hints->UIRange->Min == 20.0")));
		ASSERT_THAT(IsTrue(20000.0 == Hints->UIRange->Max, TEXT("Hints->UIRange->Max == 20000.0")));
		ASSERT_THAT(IsTrue(Hints->Unit == ENumericUnit::Hertz, TEXT("Unit is Hertz")));
		ASSERT_THAT(IsTrue(Hints->Scale == ENumericScale::Logarithmic, TEXT("Scale is Logarithmic")));
		ASSERT_THAT(IsTrue(1 == Annotated.GetDefaults().Num(), TEXT("Annotated.GetDefaults().Num() == 1")));
		float Literal = 0.0f;
		ASSERT_THAT(IsTrue(Annotated.GetDefaults()[0].Literal.TryGet(Literal), TEXT("Default literal is a float")));
		ASSERT_THAT(IsTrue(-100.0f == Literal, TEXT("Literal == -100.0f")));
		ASSERT_THAT(IsFalse(Interface.Inputs[1].Metadata.NumericUI.IsSet(), TEXT("Unannotated input has no numeric UI metadata")));

		FMetasoundFrontendClassInput WithoutHints = Annotated;
		WithoutHints.Metadata.NumericUI.Reset();
		ASSERT_THAT(IsTrue(FMetasoundFrontendClassInput::IsFunctionalEquivalent(Annotated, WithoutHints), TEXT("Numeric UI metadata does not affect functional equivalence")));
	}

#if WITH_EDITOR
	// CacheGraphDependencyMetadataFromRegistry is declared under WITH_EDITOR, not just WITH_EDITORONLY_DATA.
	TEST_METHOD(DependencyMetadataCachesNumericUIFromRegistry)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		FModuleManager::Get().LoadModuleChecked("MetasoundGraphCore");
		FModuleManager::Get().LoadModuleChecked("MetasoundFrontend");
		FModuleManager::Get().LoadModuleChecked("MetasoundStandardNodes");

		INodeClassRegistry* NodeClassRegistry = INodeClassRegistry::Get();
		ASSERT_THAT(IsNotNull(NodeClassRegistry));

		const FNodeClassRegistryKey RegistryKey(
			EMetasoundFrontendClassType::External,
			FMetasoundFrontendClassName{
				static_cast<FName>(StandardNodes::Namespace),
				TEXT("One-Pole High Pass Filter"),
				static_cast<FName>(StandardNodes::AudioVariant) },
			1,
			0);

		FMetasoundFrontendClass Dependency;
		ASSERT_THAT(IsTrue(NodeClassRegistry->FindFrontendClassFromRegistered(RegistryKey, Dependency), TEXT("High pass filter is registered")));

		auto FindCutoffFrequency = [](FMetasoundFrontendClass& InClass)
		{
			return InClass.GetDefaultInterface().Inputs.FindByPredicate([](const FMetasoundFrontendClassInput& Input)
			{
				return Input.Name == FName(TEXT("Cutoff Frequency"));
			});
		};

		FMetasoundFrontendClassInput* CutoffFrequency = FindCutoffFrequency(Dependency);
		ASSERT_THAT(IsNotNull(CutoffFrequency));
		ASSERT_THAT(IsTrue(CutoffFrequency->Metadata.NumericUI.IsSet(), TEXT("Registered class has numeric UI metadata")));
		ASSERT_THAT(IsTrue(CutoffFrequency->Metadata.NumericUI->UIRange.IsSet(), TEXT("Registered class has a UI range")));
		const FVertexNumericMetadata ExpectedNumericUI = CutoffFrequency->Metadata.NumericUI.GetValue();
		CutoffFrequency->Metadata.NumericUI.Reset();

		ASSERT_THAT(IsTrue(FMetasoundFrontendClass::CacheGraphDependencyMetadataFromRegistry(Dependency), TEXT("Dependency metadata cached from registry")));

		CutoffFrequency = FindCutoffFrequency(Dependency);
		ASSERT_THAT(IsNotNull(CutoffFrequency));
		ASSERT_THAT(IsTrue(CutoffFrequency->Metadata.NumericUI.IsSet(), TEXT("Numeric UI metadata restored")));
		ASSERT_THAT(IsTrue(CutoffFrequency->Metadata.NumericUI->UIRange.IsSet(), TEXT("UI range restored")));
		ASSERT_THAT(IsTrue(ExpectedNumericUI.UIRange->Min == CutoffFrequency->Metadata.NumericUI->UIRange->Min, TEXT("Cached value matches registry")));
		ASSERT_THAT(IsTrue(ExpectedNumericUI.UIRange->Max == CutoffFrequency->Metadata.NumericUI->UIRange->Max, TEXT("Cached value matches registry")));
		ASSERT_THAT(IsTrue(CutoffFrequency->Metadata.NumericUI->Unit == ExpectedNumericUI.Unit, TEXT("Unit restored")));
		ASSERT_THAT(IsTrue(CutoffFrequency->Metadata.NumericUI->Scale == ExpectedNumericUI.Scale, TEXT("Scale restored")));
		ASSERT_THAT(IsTrue(ExpectedNumericUI.Exponent == CutoffFrequency->Metadata.NumericUI->Exponent, TEXT("Cached value matches registry")));
	}
#endif // WITH_EDITOR

	TEST_METHOD(NumericUIPreservesTypedAnnotationsInMemory)
	{
		using namespace Metasound;
		using namespace Metasound::Test::FrontendNumericMetadata;

		for (ENumericUnit Unit : { ENumericUnit::Unspecified, ENumericUnit::Hertz, ENumericUnit::Seconds,
			ENumericUnit::Milliseconds, ENumericUnit::Decibels, ENumericUnit::LinearGain, ENumericUnit::Semitones,
			ENumericUnit::Degrees, ENumericUnit::Radians, ENumericUnit::Ratio, ENumericUnit::Percent })
		{
			for (ENumericScale Scale : { ENumericScale::Linear, ENumericScale::Logarithmic, ENumericScale::Power })
			{
				FMetasoundFrontendVertexMetadata Original;
				Original.NumericUI = NumericUI::Range(0.125, 12345.5, Unit, Scale, 2.5);
				const FMetasoundFrontendVertexMetadata Copy = Original;
				const TOptional<FVertexNumericMetadata>& Hints = Copy.NumericUI;
				ASSERT_THAT(IsTrue(Hints.IsSet(), TEXT("Copy has numeric UI metadata")));
				ASSERT_THAT(IsTrue(Hints->UIRange.IsSet(), TEXT("Copy has a UI range")));
				ASSERT_THAT(IsTrue(0.125 == Hints->UIRange->Min, TEXT("Hints->UIRange->Min == 0.125")));
				ASSERT_THAT(IsTrue(12345.5 == Hints->UIRange->Max, TEXT("Hints->UIRange->Max == 12345.5")));
				ASSERT_THAT(IsTrue(Hints->Unit == Unit, TEXT("Copy preserves unit")));
				ASSERT_THAT(IsTrue(Hints->Scale == Scale, TEXT("Copy preserves scale")));
				ASSERT_THAT(IsTrue(2.5 == Hints->Exponent, TEXT("Hints->Exponent == 2.5")));

				FMetasoundFrontendVertexMetadata Assigned;
				Assigned = Original;
				ASSERT_THAT(IsTrue(Assigned.NumericUI.IsSet(), TEXT("Assignment has numeric UI metadata")));
				ASSERT_THAT(IsTrue(Assigned.NumericUI->Unit == Unit, TEXT("Assignment preserves unit")));
				ASSERT_THAT(IsTrue(Assigned.NumericUI->Scale == Scale, TEXT("Assignment preserves scale")));
			}
		}

		FMetasoundFrontendVertexMetadata UnitsOnly;
		UnitsOnly.NumericUI = MakeUnitsOnlyMetadata();
		const FMetasoundFrontendVertexMetadata UnitsOnlyCopy = UnitsOnly;
		ASSERT_THAT(IsTrue(UnitsOnlyCopy.NumericUI.IsSet(), TEXT("Units-only copy has numeric UI metadata")));
		ASSERT_THAT(IsFalse(UnitsOnlyCopy.NumericUI->UIRange.IsSet(), TEXT("Units-only copy has no UI range")));
		ASSERT_THAT(IsTrue(UnitsOnlyCopy.NumericUI->Unit == ENumericUnit::Seconds, TEXT("Units-only copy keeps unit")));

		FMetasoundFrontendVertexMetadata EmptyPayload;
		EmptyPayload.NumericUI = FVertexNumericMetadata{};
		const FMetasoundFrontendVertexMetadata EmptyPayloadCopy = EmptyPayload;
		ASSERT_THAT(IsTrue(EmptyPayloadCopy.NumericUI.IsSet(), TEXT("Empty payload copy has numeric UI metadata")));
		ASSERT_THAT(IsFalse(EmptyPayloadCopy.NumericUI->UIRange.IsSet(), TEXT("Empty payload copy has no UI range")));
		ASSERT_THAT(IsTrue(EmptyPayloadCopy.NumericUI->Unit == ENumericUnit::Unspecified, TEXT("Empty payload copy has unspecified unit")));

		FMetasoundFrontendVertexMetadata Cleared;
		Cleared.NumericUI = NumericUI::FrequencyHz(20.0, 20000.0);
		Cleared.NumericUI.Reset();
		ASSERT_THAT(IsFalse(Cleared.NumericUI.IsSet(), TEXT("Reset clears numeric UI metadata")));
		ASSERT_THAT(IsFalse(FMetasoundFrontendVertexMetadata{}.NumericUI.IsSet(), TEXT("Default metadata has no numeric UI metadata")));
	}

	TEST_METHOD(NumericUIIsNotReflectedOrPersisted)
	{
		using namespace Metasound;
		using namespace Metasound::Test::FrontendNumericMetadata;

		for (const TCHAR* PropertyName : { TEXT("NumericUI"), TEXT("bHasNumericUI"), TEXT("bHasNumericUIRange"), TEXT("NumericUIMin"),
			TEXT("NumericUIMax"), TEXT("NumericUIUnit"), TEXT("NumericUIScale"), TEXT("NumericUIExponent") })
		{
			const FProperty* Property = FMetasoundFrontendVertexMetadata::StaticStruct()->FindPropertyByName(PropertyName);
			ASSERT_THAT(IsNull(Property, *FString::Printf(TEXT("'%s' is not a reflected property"), PropertyName)));
		}

		FMetasoundFrontendVertexMetadata Original;
		Original.SetDisplayName(FText::FromString(TEXT("Frequency")));
		Original.SetDescription(FText::FromString(TEXT("An existing reflected description.")));
		Original.SortOrderIndex = 7;
		Original.bIsAdvancedDisplay = true;
		Original.NumericUI = NumericUI::FrequencyHz(20.0, 20000.0);

		FMetasoundFrontendVertexMetadata Loaded;
		ASSERT_THAT(IsTrue(RoundTripMetadata(Original, Loaded), TEXT("Round trip succeeded")));
		ASSERT_THAT(IsFalse(Loaded.NumericUI.IsSet(), TEXT("Numeric UI metadata is not persisted")));
		const FMetasoundFrontendVertexMetadata& ConstOriginal = Original;
		const FMetasoundFrontendVertexMetadata& ConstLoaded = Loaded;
		ASSERT_THAT(IsTrue(ConstLoaded.GetDisplayName().EqualTo(ConstOriginal.GetDisplayName()), TEXT("Display name persisted")));
		ASSERT_THAT(IsTrue(ConstLoaded.GetDescription().EqualTo(ConstOriginal.GetDescription()), TEXT("Description persisted")));
		ASSERT_THAT(AreEqual(Original.SortOrderIndex, Loaded.SortOrderIndex));
		ASSERT_THAT(AreEqual(Original.bIsAdvancedDisplay, Loaded.bIsAdvancedDisplay));

		FMetasoundFrontendVertexMetadata FilteredLoaded;
		ASSERT_THAT(IsTrue(RoundTripMetadata(Original, FilteredLoaded, true), TEXT("Filtered round trip succeeded")));
		ASSERT_THAT(IsFalse(FilteredLoaded.NumericUI.IsSet(), TEXT("Numeric UI metadata is not persisted when filtering editor-only data")));
		ASSERT_THAT(IsTrue(Original.NumericUI.IsSet(), TEXT("Round trip does not modify the source")));

		Original.NumericUI = MakeUnitsOnlyMetadata();
		FMetasoundFrontendVertexMetadata UnitsOnlyLoaded;
		ASSERT_THAT(IsTrue(RoundTripMetadata(Original, UnitsOnlyLoaded), TEXT("Units-only round trip succeeded")));
		ASSERT_THAT(IsFalse(UnitsOnlyLoaded.NumericUI.IsSet(), TEXT("Units-only metadata is not persisted")));

		Original.NumericUI = FVertexNumericMetadata{};
		FMetasoundFrontendVertexMetadata EmptyPayloadLoaded;
		ASSERT_THAT(IsTrue(RoundTripMetadata(Original, EmptyPayloadLoaded), TEXT("Empty payload round trip succeeded")));
		ASSERT_THAT(IsFalse(EmptyPayloadLoaded.NumericUI.IsSet(), TEXT("Empty payload metadata is not persisted")));
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
