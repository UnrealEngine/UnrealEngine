// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/Dsp.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableMIDIToFreqNode"

namespace Metasound::Experimental
{
	namespace ConfigurableMIDIToFreqNodePrivate
	{
		METASOUND_PARAM(InputMidi, "MIDI In", "A value representing a MIDI note value.");
		METASOUND_PARAM(OutputFreq, "Out Frequency", "Output frequency value in hertz that corresponds to the input Midi note value.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "MIDI To Frequency", "" };

		// Defaulting to Middle C
		constexpr int32 DefaultMidiNote = 60;

		// Returns frequency as an int32 with truncation of the whole hertz
		int32 GetFreqValue(int32 InMidi)
		{
			return static_cast<int32>(Audio::GetFrequencyFromMidi(static_cast<float>(FMath::Clamp(InMidi, 0, 127))));
		}

		float GetFreqValue(float InMidi)
		{
			return Audio::GetFrequencyFromMidi(FMath::Clamp(InMidi, 0.0f, 127.0f));
		}

		bool IsValueEqual(int32 InValueA, int32 InValueB)
		{
			return InValueA == InValueB;
		}

		bool IsValueEqual(float InValueA, float InValueB)
		{
			return FMath::IsNearlyEqual(InValueA, InValueB);
		}

		FNodeClassMetadata CreateConfigurableMIDIToFreqNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<int32, float>
				{
					METASOUND_GET_PARAM_NAME(InputMidi),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputMidi),
					DefaultMidiNote, static_cast<float>(DefaultMidiNote)
				},

				// Not part of the variant: every registration this replaces output a float frequency.
				TOutputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputFreq))
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableMIDIToFreqNodeName", "MIDI To Frequency"),
				METASOUND_LOCTEXT("ConfigurableMIDIToFreqNodeDescription", "Converts a Midi note value to a frequency (hz) value."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableMIDIToFreqPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Music },
				{ METASOUND_LOCTEXT("ConfigurableMIDIToFreqPitchKeyword", "Pitch") }
			};
		}
	}

	// Collapses UE.MIDI To Frequency's two per-data-type registrations. The variant vertex resolves the type at
	// operator creation, so one operator template covers both of them.
	template<typename ValueType>
	class TConfigurableMIDIToFreqOperator : public TExecutableOperator<TConfigurableMIDIToFreqOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableMIDIToFreqNodePrivate;

			TDataReadReference<ValueType> MidiNote = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputMidi), InParams.OperatorSettings);

			return MakeUnique<TConfigurableMIDIToFreqOperator>(MidiNote);
		}

		TConfigurableMIDIToFreqOperator(const TDataReadReference<ValueType>& InMidiNote)
			: MidiNote(InMidiNote)
			, FreqOutput(FFloatWriteRef::CreateNew(0.0f))
			, PrevMidiNote(*InMidiNote)
		{
			UpdateFreq();
		}

		virtual ~TConfigurableMIDIToFreqOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMIDIToFreqNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMidi), MidiNote);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMIDIToFreqNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputFreq), FreqOutput);
		}

		void Execute()
		{
			using namespace ConfigurableMIDIToFreqNodePrivate;

			// Only recompute when the note changes
			if (!IsValueEqual(*MidiNote, PrevMidiNote))
			{
				UpdateFreq();
			}
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			UpdateFreq();
		}

	private:
		void UpdateFreq()
		{
			using namespace ConfigurableMIDIToFreqNodePrivate;

			PrevMidiNote = *MidiNote;
			*FreqOutput = GetFreqValue(PrevMidiNote);
		}

		TDataReadReference<ValueType> MidiNote;
		FFloatWriteRef FreqOutput;

		// Last note the output was computed from, to catch a change.
		ValueType PrevMidiNote;
	};

	using FConfigurableMIDIToFreqNode = TVariantNodeFacade<
		TConfigurableMIDIToFreqOperator,
		FVariantTypes<int32, float>,
		&ConfigurableMIDIToFreqNodePrivate::CreateConfigurableMIDIToFreqNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableMIDIToFreqNode);

#if WITH_EDITOR
	namespace ConfigurableMIDIToFreqNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeMIDIToFreqNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "UE", "MIDI To Frequency", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableMIDIToFreqNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableMIDIToFreqNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeMIDIToFreqNodeUpdateEntry<int32>(),
					MakeMIDIToFreqNodeUpdateEntry<float>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableMIDIToFreqNode
