// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundConfigurableRandomNode.h"

#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include "Math/RandomStream.h"
#include "MetasoundBasicNode.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundConfigurableNodeUpdate.h"
#include "MetasoundDataFactory.h"
#include "MetasoundDataReference.h"
#include "MetasoundDataTypeGetTraits.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundLog.h"
#include "MetasoundNodeConfigurationTestOptions.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableRandomNode"

namespace Metasound::Experimental
{
	namespace ConfigurableRandomNodePrivate
	{
		METASOUND_PARAM(InputNextTrigger, "Next", "Trigger to generate the next random value.");
		METASOUND_PARAM(InputResetTrigger, "Reset", "Trigger to reset the random sequence with the supplied seed. Useful to get randomized repetition.");
		METASOUND_PARAM(InputSeed, "Seed", "The seed value to use for the random node. Set to -1 to use a random seed.");
		METASOUND_PARAM(InputMin, "Min", "Min random value.");
		METASOUND_PARAM(InputMax, "Max", "Max random value.");
		METASOUND_PARAM(OutputOnNextTrigger, "On Next", "Triggers when next is triggered.");
		METASOUND_PARAM(OutputOnResetTrigger, "On Reset", "Triggers when reset is triggered.");
		METASOUND_PARAM(OutputValue, "Value", "The randomly generated value.");

		const FMetasoundFrontendClassName ClassName{ "UE", "Random", "" };

		// A seed at this value draws from a stream seeded off the CPU cycle counter instead, so every run differs.
		constexpr int32 RandomSeedSentinel = -1;

		// Bool draws an even coin flip, so it has no range to configure.
		template<typename ValueType>
		constexpr bool HasRange()
		{
			return !std::is_same_v<ValueType, bool>;
		}

		// Min and Max pin defaults per ranged Value type. Time declares its defaults in seconds.
		template<typename ValueType>
		struct TRangeDefaults;

		template<>
		struct TRangeDefaults<int32>
		{
			static constexpr int32 Min = 0;
			static constexpr int32 Max = 100;
		};

		template<>
		struct TRangeDefaults<float>
		{
			static constexpr float Min = 0.f;
			static constexpr float Max = 1.f;
		};

		template<>
		struct TRangeDefaults<FTime>
		{
			static constexpr float Min = 0.f;
			static constexpr float Max = 1.f;
		};

		// Each draw consumes exactly one value from the stream, whatever the type, so a seeded sequence stays aligned
		// across Next triggers.
		int32 GetNextValue(FRandomStream& InStream, int32 InMin, int32 InMax)
		{
			const int64 Range = int64(InMax) - int64(InMin) + 1;
			if (Range <= TNumericLimits<int32>::Max())
			{
				return InStream.RandRange(InMin, InMax);
			}
			// Wide ranges overflow RandRange. Scale all 32 bits of the stream onto the range instead.
			return int32(int64(InMin) + int64((uint64(InStream.GetUnsignedInt()) * uint64(Range)) >> 32));
		}

		float GetNextValue(FRandomStream& InStream, float InMin, float InMax)
		{
			return static_cast<float>(InStream.FRandRange(InMin, InMax));
		}

		bool GetNextValue(FRandomStream& InStream, bool, bool)
		{
			return InStream.RandRange(0, 1) != 0;
		}

		// Draws in seconds at float precision.
		FTime GetNextValue(FRandomStream& InStream, const FTime& InMin, const FTime& InMax)
		{
			const float Seconds = static_cast<float>(InStream.FRandRange(InMin.GetSeconds(), InMax.GetSeconds()));
			return FTime(Seconds);
		}

		// Calls InFunc for each supported Value type until it returns true.
		template<typename FuncType>
		bool ForEachDataType(FuncType&& InFunc)
		{
			return InFunc.template operator()<int32>()
				|| InFunc.template operator()<float>()
				|| InFunc.template operator()<bool>()
				|| InFunc.template operator()<FTime>();
		}

		template<typename ValueType>
		FVertexInterface CreatePairingVertexInterface()
		{
			FOutputVertexInterface OutputInterface(
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnNextTrigger)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnResetTrigger)),
				TOutputDataVertex<ValueType>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputValue))
			);

			if constexpr (HasRange<ValueType>())
			{
				using Defaults = TRangeDefaults<ValueType>;

				return FVertexInterface(
					FInputVertexInterface(
						TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputNextTrigger)),
						TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputResetTrigger)),
						TInputDataVertex<int32>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputSeed), RandomSeedSentinel),
						TInputDataVertex<ValueType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputMin), Defaults::Min),
						TInputDataVertex<ValueType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputMax), Defaults::Max)
					),
					MoveTemp(OutputInterface)
				);
			}
			else
			{
				return FVertexInterface(
					FInputVertexInterface(
						TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputNextTrigger)),
						TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputResetTrigger)),
						TInputDataVertex<int32>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputSeed), RandomSeedSentinel)
					),
					MoveTemp(OutputInterface)
				);
			}
		}

		TOptional<FVertexInterface> CreateVertexInterface(FName InDataTypeName)
		{
			TOptional<FVertexInterface> VertexInterface;
			ForEachDataType([&VertexInterface, InDataTypeName]<typename ValueType>()
			{
				if (GetMetasoundDataTypeName<ValueType>() != InDataTypeName)
				{
					return false;
				}

				VertexInterface = CreatePairingVertexInterface<ValueType>();

				return true;
			});

			return VertexInterface;
		}
	}

	// Draws a new value from a seedable stream on each Next, and rewinds the stream to its seed on each Reset. Reset is
	// handled before Next within a block, so a block carrying both outputs the second value of the rewound sequence. The
	// seed is only read on Reset and on operator reset, so changing it mid-sequence takes effect at the next rewind.
	template<typename ValueType>
	class TConfigurableRandomOperator : public TExecutableOperator<TConfigurableRandomOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableRandomNodePrivate;

			const FInputVertexInterfaceData& InputData = InParams.InputData;
			const FOperatorSettings& Settings = InParams.OperatorSettings;

			FTriggerReadRef NextTrigger = InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputNextTrigger), Settings);
			FTriggerReadRef ResetTrigger = InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputResetTrigger), Settings);
			FInt32ReadRef Seed = InputData.GetOrCreateDefaultDataReadReference<int32>(METASOUND_GET_PARAM_NAME(InputSeed), Settings);

			if constexpr (HasRange<ValueType>())
			{
				return MakeUnique<TConfigurableRandomOperator>(Settings, NextTrigger, ResetTrigger, Seed,
					InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputMin), Settings),
					InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputMax), Settings));
			}
			else
			{
				// No range pins, so the draw is handed placeholder bounds it ignores.
				return MakeUnique<TConfigurableRandomOperator>(Settings, NextTrigger, ResetTrigger, Seed,
					TDataReadReference<ValueType>::CreateNew(), TDataReadReference<ValueType>::CreateNew());
			}
		}

		TConfigurableRandomOperator(const FOperatorSettings& InSettings,
			const FTriggerReadRef& InNextTrigger,
			const FTriggerReadRef& InResetTrigger,
			const FInt32ReadRef& InSeed,
			const TDataReadReference<ValueType>& InMin,
			const TDataReadReference<ValueType>& InMax)
			: NextTrigger(InNextTrigger)
			, ResetTrigger(InResetTrigger)
			, Seed(InSeed)
			, MinValue(InMin)
			, MaxValue(InMax)
			, OnNextTrigger(FTriggerWriteRef::CreateNew(InSettings))
			, OnResetTrigger(FTriggerWriteRef::CreateNew(InSettings))
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			ResetInternal();
		}

		virtual ~TConfigurableRandomOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableRandomNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputNextTrigger), NextTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputResetTrigger), ResetTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputSeed), Seed);

			if constexpr (HasRange<ValueType>())
			{
				InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMin), MinValue);
				InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMax), MaxValue);
			}
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableRandomNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnNextTrigger), OnNextTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnResetTrigger), OnResetTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			OnResetTrigger->AdvanceBlock();
			OnNextTrigger->AdvanceBlock();

			// Value is block rate, so when several triggers land in one block only the last draw is visible, but every
			// draw still advances the stream.
			ResetTrigger->ExecuteBlock(
				[](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					EvaluateSeedChanges();
					RandomStream.Reset();

					DrawNextValue();
					OnResetTrigger->TriggerFrame(StartFrame);
				}
			);

			NextTrigger->ExecuteBlock(
				[](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					DrawNextValue();
					OnNextTrigger->TriggerFrame(StartFrame);
				}
			);
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			ResetInternal();
		}

	private:
		void ResetInternal()
		{
			using namespace ConfigurableRandomNodePrivate;

			OnNextTrigger->Reset();
			OnResetTrigger->Reset();

			// Forces EvaluateSeedChanges to (re)initialize the stream.
			bIsRandomSeeded = (*Seed == RandomSeedSentinel);
			bIsRandomStreamInitialized = false;

			EvaluateSeedChanges();
			RandomStream.Reset();

			// Value always holds a draw, so it reads as part of the sequence before the first Next.
			DrawNextValue();
		}

		// Reseeds the stream only when it has never been seeded, when the seed has changed, or when it moves between a
		// fixed seed and the random sentinel. Staying on the sentinel keeps the existing random seed, so Reset rewinds
		// to the same random sequence instead of rolling a new one.
		void EvaluateSeedChanges()
		{
			using namespace ConfigurableRandomNodePrivate;

			const int32 SeedValue = *Seed;
			if (SeedValue != RandomSeedSentinel)
			{
				if (bIsRandomSeeded || !bIsRandomStreamInitialized || SeedValue != RandomStream.GetInitialSeed())
				{
					bIsRandomStreamInitialized = true;
					bIsRandomSeeded = false;
					RandomStream.Initialize(SeedValue);
				}
			}
			else if (!bIsRandomSeeded || !bIsRandomStreamInitialized)
			{
				bIsRandomStreamInitialized = true;
				bIsRandomSeeded = true;
				RandomStream.Initialize(static_cast<int32>(FPlatformTime::Cycles()));
			}
		}

		void DrawNextValue()
		{
			*OutputValue = ConfigurableRandomNodePrivate::GetNextValue(RandomStream, *MinValue, *MaxValue);
		}

		FTriggerReadRef NextTrigger;
		FTriggerReadRef ResetTrigger;
		FInt32ReadRef Seed;
		TDataReadReference<ValueType> MinValue;
		TDataReadReference<ValueType> MaxValue;

		FTriggerWriteRef OnNextTrigger;
		FTriggerWriteRef OnResetTrigger;
		TDataWriteReference<ValueType> OutputValue;

		FRandomStream RandomStream;

		// Whether the stream was last seeded from the cycle counter rather than the Seed input.
		bool bIsRandomSeeded = false;
		bool bIsRandomStreamInitialized = false;
	};

	// Picks the operator from Value's configured type. Value is the one pin every type has, so it decides even for Bool.
	class FConfigurableRandomNode : public FBasicNode
	{
		class FFactory : public IOperatorFactory
		{
		public:
			virtual TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults) override
			{
				using namespace ConfigurableRandomNodePrivate;

				const FVertexInterface& VertexInterface = InParams.Node.GetVertexInterface();
				const FVertexName ValueVertexName = METASOUND_GET_PARAM_NAME(OutputValue);
				const FName DataTypeName = VertexInterface.ContainsOutputVertex(ValueVertexName)
					? VertexInterface.GetOutputVertex(ValueVertexName).DataTypeName
					: FName();

				TUniquePtr<IOperator> Operator;
				ForEachDataType([&]<typename ValueType>()
				{
					if (GetMetasoundDataTypeName<ValueType>() != DataTypeName)
					{
						return false;
					}

					Operator = TConfigurableRandomOperator<ValueType>::CreateOperator(InParams, OutResults);

					return true;
				});

				if (!Operator)
				{
					UE_LOGF(LogMetaSound, Error, "Random node '%ls' has no operator for Value data type '%ls'.",
						*InParams.Node.GetInstanceName().ToString(), *DataTypeName.ToString());
				}

				return Operator;
			}
		};

	public:
		static FNodeClassMetadata CreateNodeClassMetadata()
		{
			using namespace ConfigurableRandomNodePrivate;

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableRandomNodeName", "Random"),
				METASOUND_LOCTEXT("ConfigurableRandomNodeDescription", "Generates a seedable random value. Int32, Float and Time values are drawn from the given range."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableRandomPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				CreatePairingVertexInterface<float>(), // The configuration's default
				{ NodeCategories::RandomUtils },
				{ METASOUND_LOCTEXT("ConfigurableRandomKeywordRand", "Rand") }
			};
		}

		FConfigurableRandomNode(const FNodeData& InNodeData, const TSharedRef<const FNodeClassMetadata>& InClassMetadata)
			: FBasicNode(InNodeData, InClassMetadata)
			, Factory(MakeShared<FFactory, ESPMode::ThreadSafe>())
		{
		}

		virtual FOperatorFactorySharedRef GetDefaultOperatorFactory() const override
		{
			return Factory;
		}

	private:
		FOperatorFactorySharedRef Factory;
	};

	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FConfigurableRandomNode, FMetaSoundRandomNodeConfiguration);

#if WITH_EDITOR
	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableRandomNode
	{
		const TArray<NodeUpdate::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableRandomNodePrivate;

			// Every vertex keeps its name and, per data type, its type, so no remap is needed.
			static const TArray<NodeUpdate::FNodeUpdateSpec> Specs = []()
			{
				TArray<NodeUpdate::FNodeUpdateSpec> Result;
				ForEachDataType([&Result]<typename ValueType>()
				{
					const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

					NodeUpdate::FNodeUpdateSpec& Spec = Result.AddDefaulted_GetRef();
					Spec.OldClassName = FMetasoundFrontendClassName{ "UE", FName{ *FString::Printf(TEXT("Random%s"), *DataTypeName.ToString()) }, "" };
					Spec.OldMajorVersion = 1;
					Spec.NewClassName = ClassName;
					Spec.NewMajorVersion = 1;
					Spec.ConfigureReplacement = [DataTypeName](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration)
					{
						FMetaSoundRandomNodeConfiguration* Configuration = InOutConfiguration.GetMutablePtr<FMetaSoundRandomNodeConfiguration>();
						if (!Configuration)
						{
							return false;
						}

						Configuration->DataType = DataTypeName;

						return true;
					};

					return false;
				});

				return Result;
			}();

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

TArray<FPropertyTextFName> UMetasoundRandomOptionsHelper::GetDataTypeOptions()
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableRandomNodePrivate;

	TArray<FPropertyTextFName> Options;
	ForEachDataType([&Options]<typename ValueType>()
	{
		Options.Add({ .ValueString = GetMetasoundDataTypeName<ValueType>(), .DisplayName = GetMetasoundDataTypeDisplayText<ValueType>() });

		return false;
	});

	return Options;
}

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundRandomNodeConfiguration::OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableRandomNodePrivate;

	const TOptional<FVertexInterface> VertexInterface = CreateVertexInterface(DataType);
	if (!VertexInterface.IsSet())
	{
		UE_LOGF(LogMetaSound, Error, "Random does not support data type '%ls'. The node keeps its class interface.", *DataType.ToString());
		return {};
	}

	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(FMetasoundFrontendClassInterface::GenerateClassInterface(*VertexInterface));
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundRandomNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/, FName InVertexName,
	Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableRandomNodePrivate;

	// Value takes every supported type. Min and Max take only the ranged types, so Bool cannot be chosen from an input.
	const bool bIsValue = (InDirection == EVertexDirection::Output) && (InVertexName == METASOUND_GET_PARAM_NAME(OutputValue));
	const bool bIsRange = (InDirection == EVertexDirection::Input)
		&& ((InVertexName == METASOUND_GET_PARAM_NAME(InputMin)) || (InVertexName == METASOUND_GET_PARAM_NAME(InputMax)));
	if (!bIsValue && !bIsRange)
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}

	TArray<FName> DataTypes;
	ForEachDataType([&DataTypes, bIsRange]<typename ValueType>()
	{
		if (!bIsRange || HasRange<ValueType>())
		{
			DataTypes.Add(GetMetasoundDataTypeName<ValueType>());
		}
		return false;
	});

	return FMetaSoundFrontendSettableDataTypes::MakeListed(MoveTemp(DataTypes));
}

bool FMetaSoundRandomNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableRandomNodePrivate;

	if (!Super::ResolveVertexDataType(InClass, InNode, InVertexName, InDirection, InDataType, OutResolution))
	{
		return false;
	}

	const TOptional<FVertexInterface> VertexInterface = CreateVertexInterface(OutResolution.DataType);
	if (!VertexInterface.IsSet())
	{
		return false;
	}

	// Min, Max and Value share DataType, and switching to or from Bool removes or adds Min and Max. The interface diff
	// reports all of these, including the requested vertex.
	OutResolution.Changes.Reset();
	AddInterfaceChanges(InClass.GetInterfaceForNode(InNode), FMetasoundFrontendClassInterface::GenerateClassInterface(*VertexInterface),
		InVertexName, InDirection, OutResolution.Changes);
	return true;
}

bool FMetaSoundRandomNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	DataType = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetaSoundRandomNodeConfiguration::CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const
{
	// One per data type the chooser offers.
	return Metasound::Experimental::Test::CreateChooserOptionConfigurations<FMetaSoundRandomNodeConfiguration>(
		GET_MEMBER_NAME_CHECKED(FMetaSoundRandomNodeConfiguration, DataType));
}
#endif // WITH_DEV_AUTOMATION_TESTS

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableRandomNode
