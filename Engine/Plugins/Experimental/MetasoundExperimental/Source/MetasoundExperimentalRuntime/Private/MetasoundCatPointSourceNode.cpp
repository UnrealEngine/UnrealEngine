// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundCatPointSourceNode.h"

#include "ChannelAgnostic/AmbisonicDecode.h"
#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/SphericalHarmonicCalculator.h"
#include "DSP/Vbap.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeConfigurationTestOptions.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundVertex.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_CatPointSourceNode"

static_assert(FSphericalHarmonicCalculator::MaxAmbiXOrder == 32, "Keep AmbisonicOrder's ClampMax in step with MaxAmbiXOrder.");

namespace Metasound
{
	namespace CatPointSourcePrivate
	{
		METASOUND_PARAM(InputAudio,		"Input",		"Mono audio to place.");
		METASOUND_PARAM(InputAzimuth,	"Azimuth",		"Degrees from the front, positive to the right, as in CAT speaker layouts.");
		METASOUND_PARAM(InputElevation,	"Elevation",	"Degrees above the horizontal plane. The Vbap2D method ignores it.");
		METASOUND_PARAM(OutputToCat,	"Output",		"The placed audio.");

		class FCatPointSourceOperatorData final : public TOperatorData<FCatPointSourceOperatorData>
		{
		public:
			static const FLazyName OperatorDataTypeName;

			FCatPointSourceOperatorData(const FName& InToTypeName, const ECatPointSourceMethod InMethod, const int32 InAmbisonicOrder)
				: ToTypeName(InToTypeName)
				, Method(InMethod)
				, AmbisonicOrder(InAmbisonicOrder)
			{
			}

			const FName& GetToType() const
			{
				return ToTypeName;
			}

			ECatPointSourceMethod GetMethod() const
			{
				return Method;
			}

			int32 GetAmbisonicOrder() const
			{
				return AmbisonicOrder;
			}

		private:
			FName ToTypeName;
			ECatPointSourceMethod Method;
			int32 AmbisonicOrder;
		};

		const FLazyName FCatPointSourceOperatorData::OperatorDataTypeName = TEXT("FCatPointSourceOperatorData");

		// To [-180, 180). Fmod rather than FMath::UnwindDegrees, whose loop never ends for huge inputs.
		static float WrapDegrees(const float InDegrees)
		{
			const float Wrapped = FMath::Fmod(InDegrees + 180.f, 360.f);
			return (Wrapped < 0.f ? Wrapped + 360.f : Wrapped) - 180.f;
		}

		// CAT azimuth is + right; the SH calculator takes radians, + left.
		static FVector2f ToAmbiXDirection(const float InAzimuthDegrees, const float InElevationDegrees)
		{
			return { FMath::DegreesToRadians(-InAzimuthDegrees), FMath::DegreesToRadians(InElevationDegrees) };
		}
	}

	class FCatPointSourceOperator final : public TExecutableOperator<FCatPointSourceOperator>
	{
	public:
		using FCatPointSourceOperatorData = CatPointSourcePrivate::FCatPointSourceOperatorData;

		FCatPointSourceOperator(
			const FBuildOperatorParams& InParams,
			FAudioBufferReadRef&& InAudio,
			FFloatReadRef&& InAzimuth,
			FFloatReadRef&& InElevation,
			const Audio::FChannelTypeFamily& InToType,
			const FCatPointSourceOperatorData& InConfig)
			: InputAudio(MoveTemp(InAudio))
			, InputAzimuth(MoveTemp(InAzimuth))
			, InputElevation(MoveTemp(InElevation))
			, OutputCat(FChannelAgnosticTypeWriteRef::CreateNew(InParams.OperatorSettings, InToType.GetName()))
		{
			using namespace Audio;

			const int32 NumOutputChannels = OutputCat->NumChannels();
			TargetGains.SetNumZeroed(NumOutputChannels);
			PreviousGains.SetNumZeroed(NumOutputChannels);

			if (const FSoundfieldChannelTypeFamily* Soundfield = InToType.Cast<FSoundfieldChannelTypeFamily>())
			{
				Mode = EMode::Encode;
				Order = Soundfield->GetAmbisonicsOrder();
			}
			else if (const FDiscreteChannelTypeFamily* Discrete = InToType.Cast<FDiscreteChannelTypeFamily>())
			{
				Panner = Discrete->GetPanner();
				if (InConfig.GetMethod() == ECatPointSourceMethod::Vbap2D && Panner)
				{
					Mode = EMode::Vbap;
				}
				else
				{
					Mode = EMode::EncodeDecode;
					Order = FMath::Clamp(InConfig.GetAmbisonicOrder(), 1, FSphericalHarmonicCalculator::MaxAmbiXOrder);
					BuildDecodeMatrix(*Discrete);
				}
			}
		}

		virtual ~FCatPointSourceOperator() override = default;

		static FVertexInterface GetInterface(const FName InOutputFormat)
		{
			using namespace CatPointSourcePrivate;

			FInputVertexInterface InputInterface;
			InputInterface.Add(TInputDataVertex<FAudioBuffer>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAudio)));
			InputInterface.Add(TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAzimuth), 0.0f));
			InputInterface.Add(TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputElevation), 0.0f));

			FOutputVertexInterface OutputInterface;
			OutputInterface.Add(
				FOutputDataVertex(
					METASOUND_GET_PARAM_NAME(OutputToCat),
					InOutputFormat,
					METASOUND_GET_PARAM_METADATA(OutputToCat),
					EVertexAccessType::Reference));

			return FVertexInterface(InputInterface, OutputInterface);
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace CatPointSourcePrivate;

			const FCatPointSourceOperatorData* Config = CastOperatorData<const FCatPointSourceOperatorData>(InParams.Node.GetOperatorData().Get());
			if (!Config)
			{
				return MakeUnique<FNoOpOperator>();
			}

			const Audio::FChannelTypeFamily* ToType = Audio::GetChannelRegistry().FindConcreteChannel(Config->GetToType());
			if (!ToType)
			{
				return MakeUnique<FNoOpOperator>();
			}

			const FInputVertexInterfaceData& InputData = InParams.InputData;
			return MakeUnique<FCatPointSourceOperator>(
				InParams,
				InputData.GetOrCreateDefaultDataReadReference<FAudioBuffer>(METASOUND_GET_PARAM_NAME(InputAudio), InParams.OperatorSettings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputAzimuth), InParams.OperatorSettings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputElevation), InParams.OperatorSettings),
				*ToType,
				*Config);
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatPointSourcePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAudio), InputAudio);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAzimuth), InputAzimuth);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputElevation), InputElevation);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatPointSourcePrivate;
			InOutVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(OutputToCat), OutputCat);
		}

		void Reset(const FResetParams& InParams)
		{
			bHasGains = false;
			OutputCat->Zero();
		}

		void Execute()
		{
			// Non-finite input would put NaN on every channel, so treat it as front.
			const float Azimuth = FMath::IsFinite(*InputAzimuth) ? CatPointSourcePrivate::WrapDegrees(*InputAzimuth) : 0.f;
			const float Elevation = FMath::IsFinite(*InputElevation) ? FMath::Clamp(*InputElevation, -90.f, 90.f) : 0.f;
			if (!bHasGains || Azimuth != LastAzimuth || Elevation != LastElevation)
			{
				ComputeTargetGains(Azimuth, Elevation);
				LastAzimuth = Azimuth;
				LastElevation = Elevation;

				// The first block starts at its gains rather than ramping up from silence.
				if (!bHasGains)
				{
					PreviousGains = TargetGains;
					bHasGains = true;
				}
			}

			OutputCat->Zero();
			// Never written reads as silence, but is absent: the output channels stay released.
			const TArrayView<const float> Source = InputAudio->IsAbsent() ? TArrayView<const float>() : InputAudio->GetView();
			if (!Source.IsEmpty())
			{
				for (int32 Channel = 0; Channel < TargetGains.Num(); ++Channel)
				{
					const float From = PreviousGains[Channel];
					const float To = TargetGains[Channel];
					if (From == 0.f && To == 0.f)
					{
						continue;
					}

					const TArrayView<float> Destination = OutputCat->GetOrCreateChannel(Channel);
					if (From == To)
					{
						Audio::ArrayMultiplyByConstant(Source, To, Destination);
					}
					else
					{
						Audio::ArrayFade(Source, From, To, Destination);
					}
				}
			}
			PreviousGains = TargetGains;
		}

		static FNodeClassMetadata GetNodeInfo()
		{
			static const FName DefaultFormat(Metasound::FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName());
			static const FText MissingText = LOCTEXT("CatPointSourcePromptIfMissing", "Enable the MetaSoundExperimental Plugin");
			static const FText NodeNameText = LOCTEXT("CatPointSourceNodeName", "Point Source");
			static const FText NodeDescText = LOCTEXT("CatPointSourceNodeDescription", "Places a mono signal at a direction in any discrete or ambisonic CAT format.");

			FNodeClassMetadata Metadata
			{
				FNodeClassName{ "Experimental", "CatPointSource", "" },
				1, // Major version
				0, // Minor version
				NodeNameText,
				NodeDescText,
				TEXT("UE"), // Author
				MissingText, // Prompt if missing
				GetInterface(DefaultFormat),
				{}
			};
			EnumAddFlags(Metadata.AccessFlags, ENodeClassAccessFlags::Experimental);
			return Metadata;
		}

	private:
		enum class EMode : uint8
		{
			Silent,			// Composite outputs, until they have transcoders.
			Encode,			// Ambisonic output: AmbiX gains for the direction.
			EncodeDecode,	// Discrete output: AmbiX gains through the layout's mode-matching decoder.
			Vbap
		};

		void BuildDecodeMatrix(const Audio::FDiscreteChannelTypeFamily& InLayout)
		{
			using namespace Audio;

			const TArray<FDiscreteChannelTypeFamily::FSpeaker>& Speakers = InLayout.GetSpeakerOrder();

			TArray<int32, TInlineAllocator<16>> DecodedSpeakers;
			TArray<FVector2f, TInlineAllocator<16>> Directions;
			for (int32 i = 0; i < Speakers.Num(); ++i)
			{
				if (Speakers[i].IsPanTarget())
				{
					DecodedSpeakers.Add(i);
					Directions.Add(CatPointSourcePrivate::ToAmbiXDirection(Speakers[i].AzimuthDegrees, Speakers[i].ElevationDegrees));
				}
			}

			const int32 NumAmbisonicChannels = static_cast<int32>(FSphericalHarmonicCalculator::OrderToNumChannels(Order));
			TArray<float> Solved;
			Solved.SetNumUninitialized(DecodedSpeakers.Num() * NumAmbisonicChannels);
			ComputeAmbiXModeMatchingDecodeGains(Order, Directions, Solved);

			// One row per output channel, so a speaker left out of the decode keeps a zero row.
			DecodeMatrix.SetNumZeroed(Speakers.Num() * NumAmbisonicChannels);
			for (int32 j = 0; j < DecodedSpeakers.Num(); ++j)
			{
				FMemory::Memcpy(&DecodeMatrix[DecodedSpeakers[j] * NumAmbisonicChannels], &Solved[j * NumAmbisonicChannels], sizeof(float) * NumAmbisonicChannels);
			}
			AmbisonicGains.SetNumUninitialized(NumAmbisonicChannels);
		}

		void ComputeTargetGains(const float InAzimuthDegrees, const float InElevationDegrees)
		{
			using namespace Audio;

			switch (Mode)
			{
			case EMode::Encode:
			{
				const FVector2f Direction = CatPointSourcePrivate::ToAmbiXDirection(InAzimuthDegrees, InElevationDegrees);
				FSphericalHarmonicCalculator::ComputeAmbiXChannelGains(Order, Direction.X, Direction.Y, TargetGains);
				break;
			}
			case EMode::EncodeDecode:
			{
				const FVector2f Direction = CatPointSourcePrivate::ToAmbiXDirection(InAzimuthDegrees, InElevationDegrees);
				FSphericalHarmonicCalculator::ComputeAmbiXChannelGains(Order, Direction.X, Direction.Y, AmbisonicGains);
				const int32 NumAmbisonicChannels = AmbisonicGains.Num();
				for (int32 Channel = 0; Channel < TargetGains.Num(); ++Channel)
				{
					const float* Row = &DecodeMatrix[Channel * NumAmbisonicChannels];
					float Gain = 0.f;
					for (int32 k = 0; k < NumAmbisonicChannels; ++k)
					{
						Gain += Row[k] * AmbisonicGains[k];
					}
					TargetGains[Channel] = Gain;
				}
				break;
			}
			case EMode::Vbap:
			{
				IDiscretePanner::FOutputParams Result;
				Panner->ComputeGains(
					{
						.AzimuthDegrees = InAzimuthDegrees,
						.ElevationDegrees = 0.f,
						.bAllowAzimuthMirroring = true
					},
					Result);

				FMemory::Memzero(TargetGains.GetData(), TargetGains.NumBytes());
				for (const IDiscretePanner::FPanResult& PanResult : Result.Results)
				{
					if (TargetGains.IsValidIndex(PanResult.ChannelIndex))
					{
						TargetGains[PanResult.ChannelIndex] = PanResult.Gain;
					}
				}
				break;
			}
			case EMode::Silent:
				break;
			}
		}

		FAudioBufferReadRef InputAudio;
		FFloatReadRef InputAzimuth;
		FFloatReadRef InputElevation;
		FChannelAgnosticTypeWriteRef OutputCat;

		EMode Mode = EMode::Silent;
		int32 Order = 0;
		const Audio::IDiscretePanner* Panner = nullptr;

		// EncodeDecode only: output channels x ambisonic channels, row-major.
		TArray<float> DecodeMatrix;
		TArray<float> AmbisonicGains;

		TArray<float> TargetGains;
		TArray<float> PreviousGains;
		float LastAzimuth = 0.f;
		float LastElevation = 0.f;
		bool bHasGains = false;
	};

	using FCatPointSourceNode = TNodeFacade<FCatPointSourceOperator>;

	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FCatPointSourceNode, FMetaSoundCatPointSourceNodeConfiguration);
} // namespace Metasound

TArray<FPropertyTextFName> UMetasoundCatPointSourceOptionsHelper::GetPointSourceFormatOptions()
{
	using namespace Audio;

	return FChannelAgnosticUtils::MakeFormatOptions([](const FChannelTypeFamily& Format)
	{
		const bool bIsPlaceable = Format.Cast<FDiscreteChannelTypeFamily>() || Format.Cast<FSoundfieldChannelTypeFamily>();
		return bIsPlaceable && !Format.IsAbstract();
	});
}

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundCatPointSourceNodeConfiguration::OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const
{
	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(FMetasoundFrontendClassInterface::GenerateClassInterface(Metasound::FCatPointSourceOperator::GetInterface(ToType)));
}

TSharedPtr<const Metasound::IOperatorData> FMetaSoundCatPointSourceNodeConfiguration::GetOperatorData() const
{
	return MakeShared<Metasound::CatPointSourcePrivate::FCatPointSourceOperatorData>(ToType, Method, AmbisonicOrder);
}

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetaSoundCatPointSourceNodeConfiguration::CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const
{
	// ToType reshapes the output interface, so build every format the editor offers, and Vbap2D for each format that
	// has a panner.
	TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> Configurations = Metasound::Experimental::Test::CreateChooserOptionConfigurations<FMetaSoundCatPointSourceNodeConfiguration>(
		GET_MEMBER_NAME_CHECKED(FMetaSoundCatPointSourceNodeConfiguration, ToType));

	const int32 NumFormats = Configurations.Num();
	for (int32 i = 0; i < NumFormats; ++i)
	{
		const FMetaSoundCatPointSourceNodeConfiguration& Ambisonic = Configurations[i].Get<FMetaSoundCatPointSourceNodeConfiguration>();
		const Audio::FChannelTypeFamily* Format = Audio::GetChannelRegistry().FindConcreteChannel(Ambisonic.ToType);
		if (Format && Format->GetPanner())
		{
			FMetaSoundCatPointSourceNodeConfiguration Vbap = Ambisonic;
			Vbap.Method = ECatPointSourceMethod::Vbap2D;
			Configurations.Add(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundCatPointSourceNodeConfiguration>(MoveTemp(Vbap)));
		}
	}
	return Configurations;
}
#endif // WITH_DEV_AUTOMATION_TESTS

#undef LOCTEXT_NAMESPACE
