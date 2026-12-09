// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundConfigurableMapRangeNode.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "MetasoundAudioBuffer.h"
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
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableMapRangeNode"

namespace Metasound::Experimental
{
	namespace ConfigurableMapRangeNodePrivate
	{
		METASOUND_PARAM(InputValue, "In", "Input value to map.");
		METASOUND_PARAM(InputInRangeA, "In Range A", "The min input value range.");
		METASOUND_PARAM(InputInRangeB, "In Range B", "The max input value range.");
		METASOUND_PARAM(InputOutRangeA, "Out Range A", "The min output value range.");
		METASOUND_PARAM(InputOutRangeB, "Out Range B", "The max output value range.");
		METASOUND_PARAM(InputClamped, "Clamped", "Whether or not to clamp the input to the specified input range.");
		METASOUND_PARAM(OutputValue, "Out Value", "Mapped output value.");

		const FMetasoundFrontendClassName ClassName{ "UE", "MapRange", "" };

		// Range pin type for each In type.
		template<typename ValueType>
		struct TRangeType
		{
			using Type = ValueType;
		};

		template<>
		struct TRangeType<FAudioBuffer>
		{
			using Type = float;
		};

		// Range pin defaults per In type
		template<typename ValueType>
		struct TRangeDefaults
		{
			static constexpr ValueType InA = static_cast<ValueType>(0);
			static constexpr ValueType InB = static_cast<ValueType>(1);
			static constexpr ValueType OutA = static_cast<ValueType>(0);
			static constexpr ValueType OutB = static_cast<ValueType>(1);
		};

		template<>
		struct TRangeDefaults<int32>
		{
			static constexpr int32 InA = 0;
			static constexpr int32 InB = 100;
			static constexpr int32 OutA = 0;
			static constexpr int32 OutB = 100;
		};

		template<>
		struct TRangeDefaults<FAudioBuffer>
		{
			static constexpr float InA = -1.0f;
			static constexpr float InB = 1.0f;
			static constexpr float OutA = -1.0f;
			static constexpr float OutB = 1.0f;
		};

		// Calls InFunc for each supported In type until it returns true.
		template<typename FuncType>
		bool ForEachDataType(FuncType&& InFunc)
		{
			return InFunc.template operator()<int32>()
				|| InFunc.template operator()<float>()
				|| InFunc.template operator()<FAudioBuffer>();
		}

		template<typename ValueType>
		FVertexInterface CreatePairingVertexInterface()
		{
			using RangeType = typename TRangeType<ValueType>::Type;
			using Defaults = TRangeDefaults<ValueType>;

			return FVertexInterface(
				FInputVertexInterface(
					// MapRange.MapRange.<Type> declared no default on In for any type, leaving the data type's own.
					TInputDataVertex<ValueType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputValue)),
					TInputDataVertex<RangeType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputInRangeA), Defaults::InA),
					TInputDataVertex<RangeType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputInRangeB), Defaults::InB),
					TInputDataVertex<RangeType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputOutRangeA), Defaults::OutA),
					TInputDataVertex<RangeType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputOutRangeB), Defaults::OutB),
					// Every registration this replaces took a bool here, defaulting to clamped.
					TInputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputClamped), true)
				),
				FOutputVertexInterface(
					TOutputDataVertex<ValueType>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputValue))
				)
			);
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

		// In and Out Value always share DataType, so either one retypes the node.
		static bool IsValueVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return (InDirection == EVertexDirection::Input && InVertexName == METASOUND_GET_PARAM_NAME(InputValue))
				|| (InDirection == EVertexDirection::Output && InVertexName == METASOUND_GET_PARAM_NAME(OutputValue));
		}
	}

	// Int32 and Float map all pins in their own type; Audio maps an audio In to an audio Out Value through block-rate Float ranges.
	template<typename ValueType>
	class TConfigurableMapRangeOperator : public TExecutableOperator<TConfigurableMapRangeOperator<ValueType>>
	{
		using RangeType = typename ConfigurableMapRangeNodePrivate::TRangeType<ValueType>::Type;

	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableMapRangeNodePrivate;

			const FInputVertexInterfaceData& InputData = InParams.InputData;
			const FOperatorSettings& Settings = InParams.OperatorSettings;

			return MakeUnique<TConfigurableMapRangeOperator>(Settings,
				InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputValue), Settings),
				InputData.GetOrCreateDefaultDataReadReference<RangeType>(METASOUND_GET_PARAM_NAME(InputInRangeA), Settings),
				InputData.GetOrCreateDefaultDataReadReference<RangeType>(METASOUND_GET_PARAM_NAME(InputInRangeB), Settings),
				InputData.GetOrCreateDefaultDataReadReference<RangeType>(METASOUND_GET_PARAM_NAME(InputOutRangeA), Settings),
				InputData.GetOrCreateDefaultDataReadReference<RangeType>(METASOUND_GET_PARAM_NAME(InputOutRangeB), Settings),
				InputData.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(InputClamped), Settings));
		}

		TConfigurableMapRangeOperator(const FOperatorSettings& InSettings,
			const TDataReadReference<ValueType>& InInputValue,
			const TDataReadReference<RangeType>& InInRangeA,
			const TDataReadReference<RangeType>& InInRangeB,
			const TDataReadReference<RangeType>& InOutRangeA,
			const TDataReadReference<RangeType>& InOutRangeB,
			const TDataReadReference<bool>& InClamped)
			: InputValue(InInputValue)
			, InRangeA(InInRangeA)
			, InRangeB(InInRangeB)
			, OutRangeA(InOutRangeA)
			, OutRangeB(InOutRangeB)
			, bClamped(InClamped)
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			DoMapping();
		}

		virtual ~TConfigurableMapRangeOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMapRangeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValue), InputValue);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputInRangeA), InRangeA);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputInRangeB), InRangeB);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputOutRangeA), OutRangeA);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputOutRangeB), OutRangeB);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputClamped), bClamped);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMapRangeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			DoMapping();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			DoMapping();
		}

	private:
		void DoMapping()
		{
			// Int32 maps through float and truncates on the way back out
			const FVector2f InputRange{ static_cast<float>(*InRangeA), static_cast<float>(*InRangeB) };
			const FVector2f OutputRange{ static_cast<float>(*OutRangeA), static_cast<float>(*OutRangeB) };

			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				// An absent input is silence, which still maps into the output range.
				const TArrayView<const float> InView = InputValue->GetViewOrSilence();
				const TArrayView<float> OutView = OutputValue->GetOrCreateView();
				const int32 NumSamples = InView.Num();
				ensure(OutView.Num() == NumSamples);

				// Raw pointers walk the samples: TArrayView::operator[] range checks on every access, which is not
				// worth paying per sample in a render loop.
				float* OutPtr = OutView.GetData();
				const float* InPtr = InView.GetData();

				// Clamped is block-rate, so it picks the loop rather than being tested per sample.
				// MapRange.MapRange.Audio ignored it and always clamped; this honors it, as the pin's description
				// and the Int32 and Float registrations always did.
				if (*bClamped)
				{
					for (int32 Index = 0; Index < NumSamples; ++Index)
					{
						OutPtr[Index] = FMath::GetMappedRangeValueClamped(InputRange, OutputRange, InPtr[Index]);
					}
				}
				else
				{
					for (int32 Index = 0; Index < NumSamples; ++Index)
					{
						OutPtr[Index] = FMath::GetMappedRangeValueUnclamped(InputRange, OutputRange, InPtr[Index]);
					}
				}
			}
			else
			{
				const float Value = static_cast<float>(*InputValue);

				const float Mapped = *bClamped
					? FMath::GetMappedRangeValueClamped(InputRange, OutputRange, Value)
					: FMath::GetMappedRangeValueUnclamped(InputRange, OutputRange, Value);

				// Overflow risk of converting float to int32 is avoided by the UI only allowing users to set range of int32 clamp values with int32 values
				*OutputValue = static_cast<ValueType>(Mapped);
			}
		}

		TDataReadReference<ValueType> InputValue;
		TDataReadReference<RangeType> InRangeA;
		TDataReadReference<RangeType> InRangeB;
		TDataReadReference<RangeType> OutRangeA;
		TDataReadReference<RangeType> OutRangeB;
		TDataReadReference<bool> bClamped;
		TDataWriteReference<ValueType> OutputValue;
	};

	// Picks the operator from In's configured type.
	class FConfigurableMapRangeNode : public FBasicNode
	{
		class FFactory : public IOperatorFactory
		{
		public:
			virtual TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults) override
			{
				using namespace ConfigurableMapRangeNodePrivate;

				const FVertexInterface& VertexInterface = InParams.Node.GetVertexInterface();
				const FVertexName ValueVertexName = METASOUND_GET_PARAM_NAME(InputValue);
				const FName DataTypeName = VertexInterface.ContainsInputVertex(ValueVertexName)
					? VertexInterface.GetInputVertex(ValueVertexName).DataTypeName
					: FName();

				TUniquePtr<IOperator> Operator;
				ForEachDataType([&]<typename ValueType>()
				{
					if (GetMetasoundDataTypeName<ValueType>() != DataTypeName)
					{
						return false;
					}

					Operator = TConfigurableMapRangeOperator<ValueType>::CreateOperator(InParams, OutResults);

					return true;
				});

				if (!Operator)
				{
					UE_LOGF(LogMetaSound, Error, "Map Range node '%ls' has no operator for In data type '%ls'.",
						*InParams.Node.GetInstanceName().ToString(), *DataTypeName.ToString());
				}

				return Operator;
			}
		};

	public:
		static FNodeClassMetadata CreateNodeClassMetadata()
		{
			using namespace ConfigurableMapRangeNodePrivate;

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableMapRangeNodeName", "Map Range"),
				METASOUND_LOCTEXT("ConfigurableMapRangeNodeDescription", "Maps an input value in the given input range to the given output range."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableMapRangePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				CreatePairingVertexInterface<float>(), // The configuration's default
				{ NodeCategories::Math },
				{ METASOUND_LOCTEXT("ConfigurableMapRangeKeyword", "MapRange") }
			};
		}

		FConfigurableMapRangeNode(const FNodeData& InNodeData, const TSharedRef<const FNodeClassMetadata>& InClassMetadata)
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

	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FConfigurableMapRangeNode, FMetaSoundMapRangeNodeConfiguration);

#if WITH_EDITOR
	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableMapRangeNode
	{
		const TArray<NodeUpdate::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableMapRangeNodePrivate;

			// The replacement keeps every vertex name and, per data type, every vertex type (Audio keeps its Float
			// range pins), so no remap is needed and migrated nodes keep all their connections.
			static const TArray<NodeUpdate::FNodeUpdateSpec> Specs = []()
			{
				TArray<NodeUpdate::FNodeUpdateSpec> Result;
				ForEachDataType([&Result]<typename ValueType>()
				{
					const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

					NodeUpdate::FNodeUpdateSpec& Spec = Result.AddDefaulted_GetRef();
					Spec.OldClassName = FMetasoundFrontendClassName{ "MapRange", "MapRange", DataTypeName };
					Spec.OldMajorVersion = 1;
					Spec.NewClassName = ClassName;
					Spec.NewMajorVersion = 1;
					Spec.ConfigureReplacement = [DataTypeName](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration)
					{
						FMetaSoundMapRangeNodeConfiguration* Configuration = InOutConfiguration.GetMutablePtr<FMetaSoundMapRangeNodeConfiguration>();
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

TArray<FPropertyTextFName> UMetasoundMapRangeOptionsHelper::GetDataTypeOptions()
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableMapRangeNodePrivate;

	TArray<FPropertyTextFName> Options;
	ForEachDataType([&Options]<typename ValueType>()
	{
		Options.Add({ .ValueString = GetMetasoundDataTypeName<ValueType>(), .DisplayName = GetMetasoundDataTypeDisplayText<ValueType>() });

		return false;
	});

	return Options;
}

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundMapRangeNodeConfiguration::OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableMapRangeNodePrivate;

	const TOptional<FVertexInterface> VertexInterface = CreateVertexInterface(DataType);
	if (!VertexInterface.IsSet())
	{
		UE_LOGF(LogMetaSound, Error, "Map Range does not support data type '%ls'. The node keeps its class interface.", *DataType.ToString());

		return {};
	}

	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(FMetasoundFrontendClassInterface::GenerateClassInterface(*VertexInterface));
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundMapRangeNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/, FName InVertexName,
	Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableMapRangeNodePrivate;

	if (!IsValueVertex(InVertexName, InDirection))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}

	TArray<FName> DataTypes;
	ForEachDataType([&DataTypes]<typename ValueType>()
	{
		DataTypes.Add(GetMetasoundDataTypeName<ValueType>());
		return false;
	});

	return FMetaSoundFrontendSettableDataTypes::MakeListed(MoveTemp(DataTypes));
}

bool FMetaSoundMapRangeNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableMapRangeNodePrivate;

	if (!Super::ResolveVertexDataType(InClass, InNode, InVertexName, InDirection, InDataType, OutResolution))
	{
		return false;
	}

	// In, Out Value and the range pins all follow DataType, except Audio uses Float ranges.
	const TOptional<FVertexInterface> VertexInterface = CreateVertexInterface(OutResolution.DataType);
	if (!VertexInterface.IsSet())
	{
		return false;
	}

	// The interface diff also reports the requested vertex.
	OutResolution.Changes.Reset();
	AddInterfaceChanges(InClass.GetInterfaceForNode(InNode), FMetasoundFrontendClassInterface::GenerateClassInterface(*VertexInterface),
		InVertexName, InDirection, OutResolution.Changes);
	return true;
}

bool FMetaSoundMapRangeNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	DataType = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetaSoundMapRangeNodeConfiguration::CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const
{
	// One per data type the chooser offers.
	return Metasound::Experimental::Test::CreateChooserOptionConfigurations<FMetaSoundMapRangeNodeConfiguration>(
		GET_MEMBER_NAME_CHECKED(FMetaSoundMapRangeNodeConfiguration, DataType));
}
#endif // WITH_DEV_AUTOMATION_TESTS

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableMapRangeNode
