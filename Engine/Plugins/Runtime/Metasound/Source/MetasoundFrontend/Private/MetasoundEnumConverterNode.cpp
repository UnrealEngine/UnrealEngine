// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundEnumConverterNode.h"

#include "MetasoundEnum.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"

#define LOCTEXT_NAMESPACE "MetasoundEnumConverterNode"

namespace Metasound
{
	namespace EnumConversionPrivate
	{
		METASOUND_PARAM(Input,  "Input",  "Value to convert.");
		METASOUND_PARAM(Output, "Output", "Converted value.");

		// Class identity, shared with the node update transform that migrates the old generated
		// converters onto these. Major/minor must match the registered nodes below.
		static constexpr int32 MajorVersion = 1;
		static constexpr int32 MinorVersion = 0;

		static const FNodeClassName EnumToIntClassName   { "Convert", "EnumToInt",   "ToInt" };
		static const FNodeClassName EnumToStringClassName{ "Convert", "EnumToString", "ToString" };
		static const FNodeClassName IntToEnumClassName   { "Convert", "EnumFromInt", "FromInt" };

		// The generated converters drew as a small icon with no title or pin names, and the two
		// fixed conversions keep that look so migrated graphs read unchanged. The asymmetry with
		// Enum From Int is deliberate rather than an oversight: Enum To Int and Enum To String
		// discard the enum type, so there is nothing about them worth reading, whereas which enum
		// Enum From Int produces is the node's whole identity and is chosen on the node itself.
		FNodeDisplayStyle GetConversionDisplayStyle()
		{
			FNodeDisplayStyle Style;
			Style.bShowName = false;
			Style.ImageName = TEXT("MetasoundEditor.Graph.Node.Conversion");
			Style.bShowInputNames = false;
			Style.bShowOutputNames = false;
			return Style;
		}

		/** Carries the concrete enum picked in FMetasoundEnumConversion down to the operator factory. */
		class FEnumOperatorData final : public TOperatorData<FEnumOperatorData>
		{
		public:
			static const FLazyName OperatorDataTypeName;

			explicit FEnumOperatorData(const FName InEnumTypeName)
				: EnumTypeName(InEnumTypeName)
			{}

			FName EnumTypeName;
		};

		// Linkage.
		const FLazyName FEnumOperatorData::OperatorDataTypeName = TEXT("FEnumOperatorData");

		static bool IsEnumDataType(const FName InDataType)
		{
			const Frontend::IDataTypeRegistry& Registry = Frontend::IDataTypeRegistry::Get();
			return Registry.IsRegistered(InDataType) && Registry.GetEnumInterfaceForDataType(InDataType).IsValid();
		}

		/** Every registered data type that carries an enum interface. Shared by the editor dropdown,
		 *  the vertex data type API, and the automated node tests.
		 */
		TArray<FName> GetRegisteredEnumDataTypeNames()
		{
			using namespace Frontend;

			TArray<FName> AllNames;
			IDataTypeRegistry::Get().GetRegisteredDataTypeNames(AllNames);

			TArray<FName> EnumNames;
			for (const FName Name : AllNames)
			{
				if (IsEnumDataType(Name))
				{
					EnumNames.Add(Name);
				}
			}
			EnumNames.Sort(FNameLexicalLess());
			return EnumNames;
		}
	}

	/** Enum -> int32. Reads through FEnumBase, so it accepts any concrete enum. */
	class FEnumToIntOperator final : public TExecutableOperator<FEnumToIntOperator>
	{
	public:
		FEnumToIntOperator(const TDataReadReference<FEnumBase>& InFromDataReference, const TDataWriteReference<int32>& InToDataReference)
			: FromData(InFromDataReference)
			, ToData(InToDataReference)
		{
			Execute();
		}

		virtual ~FEnumToIntOperator() override = default;

		virtual void BindInputs(FInputVertexInterfaceData& InVertexData) override
		{
			using namespace EnumConversionPrivate;
			InVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(Input), FromData);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InVertexData) override
		{
			using namespace EnumConversionPrivate;
			InVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(Output), ToData);
		}

		void Execute()
		{
			*ToData = FromData->ToInt();
		}

		void Reset(const FResetParams&)
		{
			Execute();
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults&)
		{
			using namespace EnumConversionPrivate;

			return MakeUnique<FEnumToIntOperator>(
				InParams.InputData.GetOrCreateDefaultDataReadReference<FEnumBase>(METASOUND_GET_PARAM_NAME(Input), InParams.OperatorSettings),
				TDataWriteReference<int32>::CreateNew());
		}

		static FVertexInterface GetVertexInterface()
		{
			using namespace EnumConversionPrivate;

			return FVertexInterface
			{
				FInputVertexInterface
				{
					TInputDataVertex<FEnumBase>(METASOUND_GET_PARAM_NAME(Input), METASOUND_GET_PARAM_METADATA(Input))
				},
				FOutputVertexInterface
				{
					TOutputDataVertex<int32>(METASOUND_GET_PARAM_NAME(Output), METASOUND_GET_PARAM_METADATA(Output))
				}
			};
		}

		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				return FNodeClassMetadata
				{
					EnumConversionPrivate::EnumToIntClassName,
					EnumConversionPrivate::MajorVersion,
					EnumConversionPrivate::MinorVersion,
					LOCTEXT("EnumToIntNode_Name", "Enum To Int"),
					LOCTEXT("EnumToIntNode_Description", "Converts any enum to its underlying integer value."),
					{ }, // Author
					{ }, // Prompt if missing
					GetVertexInterface(),
					{ LOCTEXT("EnumConverterNode_Category", "Conversions") },
					{ LOCTEXT("EnumConverterNode_KeywordEnum", "Enum") },
					EnumConversionPrivate::GetConversionDisplayStyle()
				};
			};
			static const FNodeClassMetadata Metadata = Create();
			return Metadata;
		}

	private:
		TDataReadReference<FEnumBase> FromData;
		TDataWriteReference<int32> ToData;
	};

	/** Enum -> FString, using the enum's entry key. Empty when the value is not a known entry. */
	class FEnumToStringOperator final : public TExecutableOperator<FEnumToStringOperator>
	{
	public:
		FEnumToStringOperator(const TDataReadReference<FEnumBase>& InFromDataReference, const TDataWriteReference<FString>& InToDataReference)
			: FromData(InFromDataReference)
			, ToData(InToDataReference)
		{
			Execute();
		}

		virtual ~FEnumToStringOperator() override = default;

		virtual void BindInputs(FInputVertexInterfaceData& InVertexData) override
		{
			using namespace EnumConversionPrivate;
			InVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(Input), FromData);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InVertexData) override
		{
			using namespace EnumConversionPrivate;
			InVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(Output), ToData);
		}

		void Execute()
		{
			// Stringifying costs an allocation, and an enum pin usually holds still for many blocks.
			const int32 CurrentValue = FromData->ToInt();
			if (LastConvertedValue.IsSet() && *LastConvertedValue == CurrentValue)
			{
				return;
			}
			LastConvertedValue = CurrentValue;

			if (const TOptional<FName> Name = FromData->ToName())
			{
				Name->ToString(*ToData);
			}
			else
			{
				ToData->Reset();
			}
		}

		void Reset(const FResetParams&)
		{
			LastConvertedValue.Reset();
			Execute();
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults&)
		{
			using namespace EnumConversionPrivate;

			return MakeUnique<FEnumToStringOperator>(
				InParams.InputData.GetOrCreateDefaultDataReadReference<FEnumBase>(METASOUND_GET_PARAM_NAME(Input), InParams.OperatorSettings),
				TDataWriteReference<FString>::CreateNew());
		}

		static FVertexInterface GetVertexInterface()
		{
			using namespace EnumConversionPrivate;

			return FVertexInterface
			{
				FInputVertexInterface
				{
					TInputDataVertex<FEnumBase>(METASOUND_GET_PARAM_NAME(Input), METASOUND_GET_PARAM_METADATA(Input))
				},
				FOutputVertexInterface
				{
					TOutputDataVertex<FString>(METASOUND_GET_PARAM_NAME(Output), METASOUND_GET_PARAM_METADATA(Output))
				}
			};
		}

		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				return FNodeClassMetadata
				{
					EnumConversionPrivate::EnumToStringClassName,
					EnumConversionPrivate::MajorVersion,
					EnumConversionPrivate::MinorVersion,
					LOCTEXT("EnumToStringNode_Name", "Enum To String"),
					LOCTEXT("EnumToStringNode_Description", "Converts any enum to the key of its current entry."),
					{ }, // Author
					{ }, // Prompt if missing
					GetVertexInterface(),
					{ LOCTEXT("EnumConverterNode_Category", "Conversions") },
					{ LOCTEXT("EnumConverterNode_KeywordEnum", "Enum") },
					EnumConversionPrivate::GetConversionDisplayStyle()
				};
			};
			static const FNodeClassMetadata Metadata = Create();
			return Metadata;
		}

	private:
		TDataReadReference<FEnumBase> FromData;
		TDataWriteReference<FString> ToData;

		TOptional<int32> LastConvertedValue;
	};

	/** int32 -> a concrete enum chosen by FMetasoundEnumConversion. Values that are not a valid
	 *  entry of that enum reset the output to that enum's default, matching the generated converter
	 *  this replaces.
	 */
	class FIntToEnumOperator final : public TExecutableOperator<FIntToEnumOperator>
	{
	public:
		FIntToEnumOperator(const TDataReadReference<int32>& InFromDataReference, const TDataWriteReference<FEnumBase>& InToDataReference)
			: FromData(InFromDataReference)
			, ToData(InToDataReference)
		{
			Execute();
		}

		virtual ~FIntToEnumOperator() override = default;

		virtual void BindInputs(FInputVertexInterfaceData& InVertexData) override
		{
			using namespace EnumConversionPrivate;
			InVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(Input), FromData);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InVertexData) override
		{
			using namespace EnumConversionPrivate;
			InVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(Output), ToData);
		}

		void Execute()
		{
			const int32 FromInt = *FromData;

			if (!ToData->FromInt(FromInt))
			{
				// Matches the generated converter this replaces: an int that is not an entry of the
				// enum resets the output to the enum's default. Holding the last good value instead
				// would silently change the behaviour of any graph driving an enum from arithmetic.
				//
				// Warn once per operator, not per distinct value. Execute runs per block on the
				// audio thread, and any latch that re-arms on a value change is defeated by an
				// input alternating between two bad values - which logs on every block.
				if (!bHasLoggedInvalidEnum)
				{
					UE_LOGF(LogMetaSound, Warning, "Cannot convert int32 value '%d' to enum type '%ls'. No valid corresponding enum value exists, so returning enum default value instead.",
						FromInt, *ToData->GetDataTypeName().ToString());
					bHasLoggedInvalidEnum = true;
				}
				ToData->SetToDefault();
			}
		}

		void Reset(const FResetParams&)
		{
			bHasLoggedInvalidEnum = false;
			Execute();
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults&)
		{
			using namespace EnumConversionPrivate;
			using namespace Frontend;

			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const FEnumOperatorData* OperatorData = CastOperatorData<const FEnumOperatorData>(InParams.Node.GetOperatorData().Get());
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

			TDataReadReference<int32> ReadRef = InParams.InputData.GetOrCreateDefaultDataReadReference<int32>(
				METASOUND_GET_PARAM_NAME(Input), InParams.OperatorSettings);

			if (OperatorData && !OperatorData->EnumTypeName.IsNone())
			{
				// Factory create the concrete enum, then hold it through its polymorphic base. Seeded
				// with the enum's own default rather than 0, which an entry table is not obliged to
				// contain - constructing from a value that is not an entry logs a conversion warning.
				const IDataTypeRegistryEntry* Entry = IDataTypeRegistry::Get().FindDataTypeRegistryEntry(OperatorData->EnumTypeName);
				const FLiteral DefaultLiteral = IDataTypeRegistry::Get().CreateDefaultLiteral(OperatorData->EnumTypeName);
				TOptional<FAnyDataReference> WriteRefAny = Entry
					? Entry->CreateDataReference(EDataReferenceAccessType::Write, DefaultLiteral, InParams.OperatorSettings)
					: TOptional<FAnyDataReference>();

				if (WriteRefAny.IsSet())
				{
					return MakeUnique<FIntToEnumOperator>(ReadRef, WriteRefAny->GetAs<TDataWriteReference<FEnumBase>>());
				}

				UE_LOGF(LogMetaSound, Warning, "Enum FromInt: could not create '%ls', falling back to the abstract enum base.",
					*OperatorData->EnumTypeName.ToString());
			}

			// Unconfigured, or configured with a type that is no longer registered. Bind the abstract
			// base rather than a no-op: the node has nothing to convert against, but it still honours
			// the operator contract instead of leaving its vertices unbound.
			return MakeUnique<FIntToEnumOperator>(ReadRef, TDataWriteReference<FEnumBase>::CreateNew());
		}

		static FVertexInterface GetVertexInterface(const FName InEnumDataTypeName)
		{
			using namespace EnumConversionPrivate;

			return FVertexInterface
			{
				FInputVertexInterface
				{
					TInputDataVertex<int32>(METASOUND_GET_PARAM_NAME(Input), METASOUND_GET_PARAM_METADATA(Input))
				},
				FOutputVertexInterface
				{
					FOutputDataVertex(METASOUND_GET_PARAM_NAME(Output), InEnumDataTypeName, METASOUND_GET_PARAM_METADATA(Output), EVertexAccessType::Reference)
				}
			};
		}

		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				return FNodeClassMetadata
				{
					EnumConversionPrivate::IntToEnumClassName,
					EnumConversionPrivate::MajorVersion,
					EnumConversionPrivate::MinorVersion,
					LOCTEXT("EnumFromIntNode_Name", "Enum From Int"),
					LOCTEXT("EnumFromIntNode_Description", "Converts an integer to the enum selected on the node. Values that are not an entry of that enum produce the enum's default value."),
					{ }, // Author
					{ }, // Prompt if missing
					// Unconfigured default: the abstract base. FMetasoundEnumConversion swaps in the concrete type.
					GetVertexInterface(GetMetasoundDataTypeName<FEnumBase>()),
					{ LOCTEXT("EnumConverterNode_Category", "Conversions") },
					{ LOCTEXT("EnumConverterNode_KeywordEnum", "Enum") },
					{ }
				};
			};
			static const FNodeClassMetadata Metadata = Create();
			return Metadata;
		}

	private:
		TDataReadReference<int32> FromData;
		TDataWriteReference<FEnumBase> ToData;

		bool bHasLoggedInvalidEnum = false;
	};

	using FEnumToIntNode = TNodeFacade<FEnumToIntOperator>;
	using FEnumToStringNode = TNodeFacade<FEnumToStringOperator>;
	using FIntToEnumNode = TNodeFacade<FIntToEnumOperator>;

	METASOUND_REGISTER_NODE(FEnumToIntNode);
	METASOUND_REGISTER_NODE(FEnumToStringNode);
	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FIntToEnumNode, FMetasoundEnumConversion);

	namespace EnumConversionPrivate
	{
		struct FConversionRegistration
		{
			FName FromDataType;
			FName ToDataType;
			Frontend::FNodeClassRegistryKey NodeKey;
		};

		/** Keyed on the abstract base, so these three cover every registered enum. The generated
		 *  converters they replace needed two entries per enum.
		 */
		static TArray<FConversionRegistration, TInlineAllocator<3>> GetConversionRegistrations()
		{
			const FName EnumType = GetMetasoundDataTypeName<FEnumBase>();
			const FName Int32Type = GetMetasoundDataTypeName<int32>();
			const FName StringType = GetMetasoundDataTypeName<FString>();

			return
			{
				{ EnumType,  Int32Type,  EnumConversion::GetEnumToIntNodeClassKey()    },
				{ EnumType,  StringType, EnumConversion::GetEnumToStringNodeClassKey() },
				{ Int32Type, EnumType,   EnumConversion::GetIntToEnumNodeClassKey()    }
			};
		}

		static bool RegisterEnumConversions(const Frontend::FModuleInfo&)
		{
			using namespace Frontend;

			INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
			bool bRegistered = true;
			for (const FConversionRegistration& Registration : GetConversionRegistrations())
			{
				const FConverterNodeClassInfo NodeInfo
				{
					EnumConversion::GetInputVertexName(),
					EnumConversion::GetOutputVertexName(),
					Registration.NodeKey
				};
				bRegistered &= Registry.RegisterConversionNode(FConverterNodeClassRegistryKey { Registration.FromDataType, Registration.ToDataType }, NodeInfo);
			}

			return bRegistered;
		}

		static bool UnregisterEnumConversions(const Frontend::FModuleInfo&)
		{
			using namespace Frontend;

			INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
			bool bUnregistered = true;
			for (const FConversionRegistration& Registration : GetConversionRegistrations())
			{
				bUnregistered &= Registry.UnregisterConversionNode(FConverterNodeClassRegistryKey { Registration.FromDataType, Registration.ToDataType }, Registration.NodeKey);
			}

			return bUnregistered;
		}
	}

	METASOUND_IMPLEMENT_REGISTRATION_ACTION(EnumConversions, (&EnumConversionPrivate::RegisterEnumConversions), (&EnumConversionPrivate::UnregisterEnumConversions));

} // namespace Metasound

namespace Metasound::EnumConversion
{
	FName GetInputVertexName()
	{
		return EnumConversionPrivate::InputName;
	}

	FName GetOutputVertexName()
	{
		return EnumConversionPrivate::OutputName;
	}

	Frontend::FNodeClassRegistryKey GetEnumToIntNodeClassKey()
	{
		using namespace EnumConversionPrivate;
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, EnumToIntClassName, MajorVersion, MinorVersion);
	}

	Frontend::FNodeClassRegistryKey GetEnumToStringNodeClassKey()
	{
		using namespace EnumConversionPrivate;
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, EnumToStringClassName, MajorVersion, MinorVersion);
	}

	Frontend::FNodeClassRegistryKey GetIntToEnumNodeClassKey()
	{
		using namespace EnumConversionPrivate;
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, IntToEnumClassName, MajorVersion, MinorVersion);
	}
}

TArray<FPropertyTextFName> UMetasoundEnumOptionsHelper::GetCastingOptions()
{
	TArray<FPropertyTextFName> Options;
	for (const FName Name : Metasound::EnumConversionPrivate::GetRegisteredEnumDataTypeNames())
	{
		// The value stays the registered data type name; the dropdown drops the "Enum:" namespace
		// that DEFINE_METASOUND_ENUM_BEGIN prepends, which means nothing to a sound designer.
		FString DisplayName = Name.ToString();
		DisplayName.RemoveFromStart(TEXT("Enum:"), ESearchCase::CaseSensitive);
		Options.Emplace(Name, FText::FromString(MoveTemp(DisplayName)));
	}
	return Options;
}

namespace Metasound::EnumConversionPrivate
{
	static FVertexInterface CreateConfiguredVertexInterface(const FName InEnumDataType)
	{
		return FIntToEnumOperator::GetVertexInterface(InEnumDataType.IsNone() ? GetMetasoundDataTypeName<FEnumBase>() : InEnumDataType);
	}

	static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
	{
		return (InDirection == EVertexDirection::Output) && (InVertexName == EnumConversion::GetOutputVertexName());
	}
}

TInstancedStruct<FMetasoundFrontendClassInterface> FMetasoundEnumConversion::OverrideDefaultInterface(const FMetasoundFrontendClass& /*InNodeClass*/) const
{
	using namespace Metasound::EnumConversionPrivate;

	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(
		FMetasoundFrontendClassInterface::GenerateClassInterface(CreateConfiguredVertexInterface(EnumType)));
}

TSharedPtr<const Metasound::IOperatorData> FMetasoundEnumConversion::GetOperatorData() const
{
	using namespace Metasound::EnumConversionPrivate;
	return MakeShared<FEnumOperatorData>(EnumType);
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetasoundEnumConversion::GetSettableVertexDataTypes(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName InVertexName, Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound::EnumConversionPrivate;

	if (!IsSettableVertex(InVertexName, InDirection))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}
	return FMetaSoundFrontendSettableDataTypes::MakeListed(GetRegisteredEnumDataTypeNames());
}

bool FMetasoundEnumConversion::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/,
	FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/, const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	EnumType = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetasoundEnumConversion::CreateTestConfigurations(const FMetasoundFrontendClass& /*InNodeClass*/) const
{
	TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> Configurations;
	for (const FName Name : Metasound::EnumConversionPrivate::GetRegisteredEnumDataTypeNames())
	{
		FMetasoundEnumConversion Configuration;
		Configuration.EnumType = Name;
		// Name the derived type explicitly. Make() would otherwise deduce the base and slice.
		Configurations.Add(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetasoundEnumConversion>(MoveTemp(Configuration)));
	}
	return Configurations;
}
#endif // WITH_DEV_AUTOMATION_TESTS

#undef LOCTEXT_NAMESPACE
