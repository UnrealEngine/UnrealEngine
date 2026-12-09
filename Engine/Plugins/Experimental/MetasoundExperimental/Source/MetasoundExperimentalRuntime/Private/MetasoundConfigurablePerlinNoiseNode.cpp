// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/FloatArrayMath.h"
#include "DSP/PerlinNoise.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDataFactory.h"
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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurablePerlinNoiseNode"

namespace Metasound::Experimental
{
	namespace ConfigurablePerlinNoiseNodePrivate
	{
		// Names, descriptions and categories match the Perlin Noise (float) and Perlin Noise (audio) registrations this
		// replaces, so a migrated node keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputX, "X", "Input value to the Perlin function. (Will use internal clock, in seconds, if not connected)");
		METASOUND_PARAM(InputOctaves, "Layers", "Number of layers (or Octaves) of noise to sum");
		METASOUND_PARAM(InputOffset, "Seed", "Seed (or offset) into the noise. (-1 will use system rand())");
		METASOUND_PARAM(InputMinValue, "Min Value", "Minimum output value");
		METASOUND_PARAM(InputMaxValue, "Max Value", "Maximum output value");
		METASOUND_PARAM(OutputScaled, "Output", "Scaled output based on Min and Max values");
		METASOUND_PARAM(OutputNormalized, "Normalized", "Normalized output from Perlin function (-1...1)");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Perlin Noise", "" };

		// Each octave adds a full layer of noise, so this caps the cost of a large Layers input.
		constexpr int32 MaxOctaves = 8;

		// A seed left at this value is replaced with a random one when the operator is reset.
		constexpr float RandomSeedSentinel = -1.f;

		// Clamps so the value can still be summed or scaled by InMaxMultiple without overflowing a float. This also lifts a
		// negative value up to FLT_MIN / InMaxMultiple, which the original node does too and existing content renders with.
		float SanitizeFloatInput(const float In, const float InMaxMultiple)
		{
			ensure(InMaxMultiple > 0);
			return FMath::Clamp(In, FLT_MIN / InMaxMultiple, FLT_MAX / InMaxMultiple);
		}

		FNodeClassMetadata CreateConfigurablePerlinNoiseNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputX),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputX)
				},
				TInputDataVertex<int32>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputOctaves), 1),
				TInputConstructorVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputOffset), RandomSeedSentinel),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputMinValue), -1.0f),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputMaxValue), 1.0f),

				TOutputVariantVertex<float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(OutputScaled),
					VariantName,
					METASOUND_GET_PARAM_METADATA(OutputScaled)
				},
				TOutputVariantVertex<float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(OutputNormalized),
					VariantName,
					METASOUND_GET_PARAM_METADATA(OutputNormalized)
				}
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurablePerlinNoiseNodeName", "Perlin Noise"),
				METASOUND_LOCTEXT("ConfigurablePerlinNoiseNodeDescription", "Generates 1D Perlin \"Value noise\" at control or audio rate."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurablePerlinNoisePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Generators, NodeCategories::RandomUtils },
				{ METASOUND_LOCTEXT("ConfigurablePerlinNoiseKeywordRandom", "Random"), METASOUND_LOCTEXT("ConfigurablePerlinNoiseKeywordRand", "Rand") }
			};
		}
	}

	// Collapses the control-rate and audio-rate Perlin Noise registrations. The variant vertex resolves the type at operator
	// creation, and X, Output and Normalized all share it. Each instantiation keeps its original's arithmetic, the float one
	// its per-call input sanitizing and the audio one its per-frame time ramp, so both render the same samples as the node
	// they replace.
	template<typename ValueType>
	class TConfigurablePerlinNoiseOperator : public TExecutableOperator<TConfigurablePerlinNoiseOperator<ValueType>>
	{
		static constexpr bool bIsAudioRate = std::is_same_v<ValueType, FAudioBuffer>;

	public:
		struct FInputs
		{
			TDataReadReference<ValueType> X;
			FInt32ReadRef Octaves;
			FFloatReadRef MinValue;
			FFloatReadRef MaxValue;
			bool bXConnected = false;
			float Offset = 0.f;
		};

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurablePerlinNoiseNodePrivate;

			const FOperatorSettings& Settings = InParams.OperatorSettings;
			const FInputVertexInterfaceData& InputData = InParams.InputData;

			FInputs Inputs
			{
				InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputX), Settings),
				InputData.GetOrCreateDefaultDataReadReference<int32>(METASOUND_GET_PARAM_NAME(InputOctaves), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputMinValue), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputMaxValue), Settings),
				InputData.IsVertexBound(METASOUND_GET_PARAM_NAME(InputX)),
				InputData.GetOrCreateDefaultValue<float>(METASOUND_GET_PARAM_NAME(InputOffset), Settings)
			};

			return MakeUnique<TConfigurablePerlinNoiseOperator>(InParams, MoveTemp(Inputs));
		}

		TConfigurablePerlinNoiseOperator(const FBuildOperatorParams& InParams, FInputs&& InInputs)
			: Inputs(MoveTemp(InInputs))
			, OutputScaled(TDataWriteReferenceFactory<ValueType>::CreateAny(InParams.OperatorSettings))
			, OutputNormalized(TDataWriteReferenceFactory<ValueType>::CreateAny(InParams.OperatorSettings))
			, TimeBuffer(GetTimeBufferNumFrames(Inputs.bXConnected, InParams.OperatorSettings))
		{
			Reset(InParams);
		}

		virtual ~TConfigurablePerlinNoiseOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurablePerlinNoiseNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputX), Inputs.X);
			InOutVertexData.SetValue(METASOUND_GET_PARAM_NAME(InputOffset), Inputs.Offset);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputOctaves), Inputs.Octaves);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMinValue), Inputs.MinValue);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMaxValue), Inputs.MaxValue);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurablePerlinNoiseNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputScaled), OutputScaled);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputNormalized), OutputNormalized);
		}

		void Execute()
		{
			using namespace ConfigurablePerlinNoiseNodePrivate;

			check(OutputScaled.Get());
			check(OutputNormalized.Get());

			const int32 OctavesClamped = FMath::Clamp(*Inputs.Octaves, 1, MaxOctaves);

			if constexpr (bIsAudioRate)
			{
				// Read the input when it is connected, otherwise a ramp of elapsed time in seconds.
				const FAudioBuffer* XBuffer = Inputs.X.Get();
				if (!Inputs.bXConnected)
				{
					check(XBuffer);
					GenerateTimeArray();
					XBuffer = &TimeBuffer;
				}

				const TArrayView<float> NoiseView = OutputNormalized->GetOrCreateView();
				if (XBuffer->IsAbsent())
				{
					// An absent X is zero across the block, so every frame lands on the same point of the noise.
					Audio::ArraySetToConstantInplace(NoiseView, Audio::PerlinValueNoise1D(Inputs.Offset, OctavesClamped));
				}
				else
				{
					// PerlinValueNoise1DBuffer reads one X per output frame.
					const TArrayView<const float> XView = XBuffer->GetView();
					check(XView.Num() >= NoiseView.Num());
					Audio::PerlinValueNoise1DBuffer(XView, Inputs.Offset, OctavesClamped, NoiseView);
				}

				GenerateScaledOutput();
			}
			else
			{
				// Read the input when it is connected, otherwise the elapsed time in seconds.
				const float X = Inputs.bXConnected ? *Inputs.X : GetElapsedTimeInSeconds();

				// Keep X and the offset summable without overflow, then keep the sum within what value noise can scale up to
				// 2^Octaves frequency.
				const float OffsetClamped = SanitizeFloatInput(Inputs.Offset, 2.f);
				const float XClamped = SanitizeFloatInput(X, 2.f);
				const float MaxFreq = static_cast<float>(1UL << OctavesClamped);
				const float Sum = OffsetClamped + XClamped;
				const float SumClamped = SanitizeFloatInput(Sum, MaxFreq);

				const float ValueNoise = Audio::PerlinValueNoise1D(SumClamped, OctavesClamped);

				*OutputScaled = FMath::GetMappedRangeValueClamped(FVector2f{ -1.0f, 1.0f }, FVector2f{ *Inputs.MinValue, *Inputs.MaxValue }, ValueNoise);
				*OutputNormalized = ValueNoise;
			}

			AccumulateTime();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			using namespace ConfigurablePerlinNoiseNodePrivate;

			// A seed left at the sentinel is rolled once here. The roll overwrites it, matching the node this replaces.
			if (FMath::IsNearlyEqual(Inputs.Offset, RandomSeedSentinel))
			{
				Inputs.Offset = FMath::FRand();
			}

			SampleRate = InParams.OperatorSettings.GetSampleRate();
			NumFramesPerBlock = InParams.OperatorSettings.GetNumFramesPerBlock();

			check(SampleRate > 0.f);
			check(NumFramesPerBlock > 0);

			// NumFramesElapsed deliberately survives Reset, matching the node this replaces.

			if constexpr (bIsAudioRate)
			{
				OutputScaled->Zero();
				OutputNormalized->Zero();
			}
			else
			{
				*OutputScaled = 0.f;
				*OutputNormalized = 0.f;
			}
		}

	private:
		// Only the audio-rate instantiation ramps time into a buffer, and only when nothing drives X.
		static int32 GetTimeBufferNumFrames(bool bInXConnected, const FOperatorSettings& InSettings)
		{
			if constexpr (bIsAudioRate)
			{
				return bInXConnected ? 0 : InSettings.GetNumFramesPerBlock();
			}
			else
			{
				return 0;
			}
		}

		// Fills TimeBuffer with each frame's elapsed time in seconds. Computed per frame in double rather than integrated so
		// floating point error cannot accumulate into a discontinuity.
		void GenerateTimeArray()
		{
			check(SampleRate > 0.f);

			float* TimePtr = TimeBuffer.GetOrCreateView().GetData();
			const double SampleRateReciprocal = 1.0 / SampleRate;
			const int64 StopFrame = NumFramesElapsed + NumFramesPerBlock;
			for (int64 Frame = NumFramesElapsed; Frame < StopFrame; ++Frame)
			{
				*TimePtr++ = static_cast<float>(Frame * SampleRateReciprocal);
			}
		}

		// Maps every normalized sample from [-1, 1] onto [Min Value, Max Value].
		void GenerateScaledOutput()
		{
			const TArrayView<float> ScaledView = OutputScaled->GetOrCreateView();
			const TArrayView<const float> NormalizedView = OutputNormalized->GetView();

			float* ScaledPtr = ScaledView.GetData();
			const float* NormalizedPtr = NormalizedView.GetData();
			const FVector2f MinMax{ *Inputs.MinValue, *Inputs.MaxValue };
			const FVector2f NormRange{ -1.0f, 1.0f };

			for (int32 i = 0; i < NumFramesPerBlock; ++i)
			{
				*ScaledPtr++ = FMath::GetMappedRangeValueClamped(NormRange, MinMax, *NormalizedPtr++);
			}
		}

		void AccumulateTime()
		{
			NumFramesElapsed += NumFramesPerBlock;
		}

		float GetElapsedTimeInSeconds() const
		{
			check(SampleRate > 0.f);

			return static_cast<float>(NumFramesElapsed / static_cast<double>(SampleRate));
		}

		FInputs Inputs;
		TDataWriteReference<ValueType> OutputScaled;
		TDataWriteReference<ValueType> OutputNormalized;

		// Elapsed time per frame for the audio-rate instantiation when X is unconnected. Empty otherwise.
		FAudioBuffer TimeBuffer;

		float SampleRate = 0.f;
		int32 NumFramesPerBlock = 0;

		// Frames rendered since the operator was built. 64 bits so it cannot plausibly overflow.
		int64 NumFramesElapsed = 0;
	};

	using FConfigurablePerlinNoiseNode = TVariantNodeFacade<
		TConfigurablePerlinNoiseOperator,
		FVariantTypes<float, FAudioBuffer>,
		&ConfigurablePerlinNoiseNodePrivate::CreateConfigurablePerlinNoiseNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurablePerlinNoiseNode);

#if WITH_EDITOR
	namespace ConfigurablePerlinNoiseNodePrivate
	{
		// The old registrations put the rate in the class Name and both carry the constant Variant "Audio", so the old
		// names are written out rather than derived from the data type.
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakePerlinNoiseNodeUpdateEntry(const TCHAR* InOldName)
		{
			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "UE", InOldName, "Audio" },
				1, // Old major version
				{ { VariantName, GetMetasoundDataTypeName<ValueType>() } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurablePerlinNoiseNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurablePerlinNoiseNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakePerlinNoiseNodeUpdateEntry<float>(TEXT("Perlin Noise (float)")),
					MakePerlinNoiseNodeUpdateEntry<FAudioBuffer>(TEXT("Perlin Noise (audio)"))
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurablePerlinNoiseNode
