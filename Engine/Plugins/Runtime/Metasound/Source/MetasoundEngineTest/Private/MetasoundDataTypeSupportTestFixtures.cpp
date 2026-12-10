// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundDataTypeSupportTestFixtures.h"

#include "MetasoundDataReference.h"
#include "MetasoundDataTypeRegistrationMacro.h"
#include "MetasoundEnum.h"
#include "MetasoundEnumRegistrationMacro.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundLiteral.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"

#include <atomic>

#define LOCTEXT_NAMESPACE "MetasoundDataTypeSupportTestFixtures"

namespace Metasound
{
	enum class EDataTypeSupportLateEnum : int32
	{
		First = 1,
		Second = 2
	};

	DECLARE_METASOUND_ENUM(EDataTypeSupportLateEnum, EDataTypeSupportLateEnum::First, METASOUNDENGINETEST_API, FDataTypeSupportLateEnumType,
		FDataTypeSupportLateEnumTypeInfo, FDataTypeSupportLateEnumReadRef, FDataTypeSupportLateEnumWriteRef)

	// DEFINE_METASOUND_ENUM_BEGIN registers the data type at module startup. These lines spell out its other parts, and
	// FScopedLateEnumDataType registers the data type.
	DEFINE_METASOUND_DATA_TYPE(FDataTypeSupportLateEnumType, "Enum:DataTypeSupportLateEnum");
	REGISTER_METASOUND_POLY_TYPE(FDataTypeSupportLateEnumType)

	TArrayView<const FEnumEntry> TEnumHelper<EDataTypeSupportLateEnum>::GetAllEntries()
	{
		static const FEnumEntry Entries[] =
		{
			DEFINE_METASOUND_ENUM_ENTRY(EDataTypeSupportLateEnum::First, "DataTypeSupportLateEnumFirst", "First", "DataTypeSupportLateEnumFirstTT", "First"),
			DEFINE_METASOUND_ENUM_ENTRY(EDataTypeSupportLateEnum::Second, "DataTypeSupportLateEnumSecond", "Second", "DataTypeSupportLateEnumSecondTT",
				"Second")
		};
		return Entries;
	}
} // namespace Metasound

namespace Metasound::Test::DataTypeSupportFixtures
{
	namespace FixturesPrivate
	{
		// The registry can query the configuration from any thread.
		static std::atomic<int32> NumCountedSupportAnswers = 0;

		static FName GetVariantName()
		{
			return "Type";
		}

		static FDataVertexMetadata MakeMetadata(const FText& InDescription)
		{
			return FDataVertexMetadata{ InDescription };
		}

		static FClassInterface MakeFixedInterface()
		{
			return CreateClassInterface(
				TInputDataVertex<int32>(GetInputName(), MakeMetadata(INVTEXT("Fixed input"))),
				TOutputDataVertex<int32>(GetOutputName(), MakeMetadata(INVTEXT("Fixed output")))
			);
		}

		// A variant input declares one default literal per listed data type.
		static FClassInterface MakeVariantInterface(EVertexAccessType InAccessType)
		{
			const TArray<FName> DataTypes = GetVariantDataTypes();
			TArray<FLiteral> Literals;
			Literals.SetNum(DataTypes.Num());
			return CreateClassInterface(
				FInputVariantVertex(GetInputName(), GetVariantName(), DataTypes, MakeMetadata(INVTEXT("Variant input")), InAccessType, Literals),
				FOutputVariantVertex(GetOutputName(), GetVariantName(), DataTypes, MakeMetadata(INVTEXT("Variant output")), InAccessType)
			);
		}

		struct FFixedOnlyNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::FixedOnly;

			static FClassInterface MakeClassInterface()
			{
				return MakeFixedInterface();
			}
		};

		struct FNoConfigurationNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::NoConfiguration;

			static FClassInterface MakeClassInterface()
			{
				return MakeFixedInterface();
			}
		};

		struct FValueAccessVariantNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::ValueAccessVariant;

			static FClassInterface MakeClassInterface()
			{
				return MakeVariantInterface(EVertexAccessType::Value);
			}
		};

		struct FCountingNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::Counting;

			static FClassInterface MakeClassInterface()
			{
				return MakeVariantInterface(EVertexAccessType::Reference);
			}
		};

		// Two interfaces share the Reregistered class key.
		struct FReregisteredVariantNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::Reregistered;

			static FClassInterface MakeClassInterface()
			{
				return MakeVariantInterface(EVertexAccessType::Reference);
			}
		};

		struct FReregisteredFixedNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::Reregistered;

			static FClassInterface MakeClassInterface()
			{
				return MakeFixedInterface();
			}
		};

		template<typename NodeTraits>
		class TOperator : public FNoOpOperator
		{
		public:
			static const FNodeClassMetadata& GetNodeInfo()
			{
				auto Create = []() -> FNodeClassMetadata
				{
					return FNodeClassMetadata
					{
						FNodeClassName{ GetClassName(NodeTraits::Node).Namespace, GetClassName(NodeTraits::Node).Name, "" },
						1, // Major Version
						0, // Minor Version
						INVTEXT("Vertex Data Type Support Test"),
						INVTEXT("Test node for the vertex data type support query"),
						{}, // Author
						{}, // Prompt if missing
						NodeTraits::MakeClassInterface(),
						{}, // Category
						{}, // Keywords
						FNodeDisplayStyle()
					};
				};
				static const FNodeClassMetadata Info = Create();
				return Info;
			}

			static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
			{
				return MakeUnique<TOperator>();
			}
		};

		static Frontend::FModuleInfo GetModuleInfo()
		{
#if WITH_EDITORONLY_DATA
			return Frontend::FModuleInfo{ TEXT(UE_STRINGIZE(METASOUND_PLUGIN)), TEXT(UE_STRINGIZE(METASOUND_MODULE)) };
#else
			return Frontend::FModuleInfo{};
#endif
		}

		// A void configuration struct registers the node with no configuration.
		template<typename NodeTraits, typename ConfigurationType>
		static bool RegisterTestNode()
		{
			using FOperator = TOperator<NodeTraits>;
			return Frontend::RegisterNode<TNodeFacade<FOperator>, ConfigurationType>(FOperator::GetNodeInfo(), GetModuleInfo());
		}

		template<typename NodeTraits>
		static void UnregisterTestNode()
		{
			Frontend::UnregisterNode(TOperator<NodeTraits>::GetNodeInfo(), GetModuleInfo());
		}
	} // namespace FixturesPrivate

	FMetasoundFrontendClassName GetClassName(ETestNode InNode)
	{
		switch (InNode)
		{
			case ETestNode::FixedOnly:
				return FMetasoundFrontendClassName{ "Test", "DataTypeSupportFixedOnly", "" };

			case ETestNode::NoConfiguration:
				return FMetasoundFrontendClassName{ "Test", "DataTypeSupportNoConfiguration", "" };

			case ETestNode::ValueAccessVariant:
				return FMetasoundFrontendClassName{ "Test", "DataTypeSupportValueAccessVariant", "" };

			case ETestNode::Reregistered:
				return FMetasoundFrontendClassName{ "Test", "DataTypeSupportReregistered", "" };

			case ETestNode::Counting:
			default:
				return FMetasoundFrontendClassName{ "Test", "DataTypeSupportCounting", "" };
		}
	}

	Frontend::FNodeClassRegistryKey GetRegistryKey(ETestNode InNode)
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, GetClassName(InNode), 1, 0);
	}

	FVertexName GetInputName()
	{
		return "In";
	}

	FVertexName GetOutputName()
	{
		return "Out";
	}

	TArray<FName> GetVariantDataTypes()
	{
		return { GetMetasoundDataTypeName<float>(), GetMetasoundDataTypeName<int32>() };
	}

	int32 GetNumCountedSupportAnswers()
	{
		return FixturesPrivate::NumCountedSupportAnswers.load();
	}

	void ResetNumCountedSupportAnswers()
	{
		FixturesPrivate::NumCountedSupportAnswers.store(0);
	}

	FScopedTestNodes::FScopedTestNodes()
	{
		using namespace FixturesPrivate;

		const bool bFixedOnlyRegistered = RegisterTestNode<FFixedOnlyNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>();
		const bool bNoConfigurationRegistered = RegisterTestNode<FNoConfigurationNodeTraits, void>();
		const bool bValueAccessVariantRegistered = RegisterTestNode<FValueAccessVariantNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>();
		bIsRegistered = bFixedOnlyRegistered && bNoConfigurationRegistered && bValueAccessVariantRegistered;
	}

	FScopedTestNodes::~FScopedTestNodes()
	{
		using namespace FixturesPrivate;

		UnregisterTestNode<FFixedOnlyNodeTraits>();
		UnregisterTestNode<FNoConfigurationNodeTraits>();
		UnregisterTestNode<FValueAccessVariantNodeTraits>();
	}

	bool FScopedTestNodes::IsRegistered() const
	{
		return bIsRegistered;
	}

	FScopedCountingTestNode::FScopedCountingTestNode()
	{
		using namespace FixturesPrivate;

		bIsRegistered = RegisterTestNode<FCountingNodeTraits, FMetaSoundDataTypeSupportCountingTestNodeConfiguration>();
	}

	FScopedCountingTestNode::~FScopedCountingTestNode()
	{
		using namespace FixturesPrivate;

		UnregisterTestNode<FCountingNodeTraits>();
		ResetNumCountedSupportAnswers();
	}

	bool FScopedCountingTestNode::IsRegistered() const
	{
		return bIsRegistered;
	}

	FScopedReregisteredTestNode::FScopedReregisteredTestNode(bool bInHasVariant)
		: bHasVariant(bInHasVariant)
	{
		using namespace FixturesPrivate;

		bIsRegistered = bHasVariant
			? RegisterTestNode<FReregisteredVariantNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>()
			: RegisterTestNode<FReregisteredFixedNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>();
	}

	FScopedReregisteredTestNode::~FScopedReregisteredTestNode()
	{
		using namespace FixturesPrivate;

		if (bHasVariant)
		{
			UnregisterTestNode<FReregisteredVariantNodeTraits>();
		}
		else
		{
			UnregisterTestNode<FReregisteredFixedNodeTraits>();
		}
	}

	bool FScopedReregisteredTestNode::IsRegistered() const
	{
		return bIsRegistered;
	}

	FScopedLateEnumDataType::FScopedLateEnumDataType()
	{
		bIsRegistered = Frontend::RegisterDataType<FDataTypeSupportLateEnumType, ELiteralType::Integer>(FixturesPrivate::GetModuleInfo());
	}

	FScopedLateEnumDataType::~FScopedLateEnumDataType()
	{
		if (Frontend::IDataTypeRegistry::Get().IsRegistered(GetDataTypeName()))
		{
			Frontend::UnregisterDataType<FDataTypeSupportLateEnumType>(FixturesPrivate::GetModuleInfo());
		}
	}

	bool FScopedLateEnumDataType::IsRegistered() const
	{
		return bIsRegistered;
	}

	FName FScopedLateEnumDataType::GetDataTypeName()
	{
		return GetMetasoundDataTypeName<FDataTypeSupportLateEnumType>();
	}
} // namespace Metasound::Test::DataTypeSupportFixtures

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundDataTypeSupportCountingTestNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const
{
	++Metasound::Test::DataTypeSupportFixtures::FixturesPrivate::NumCountedSupportAnswers;
	return Super::GetSettableVertexDataTypes(InClass, InNode, InVertexName, InDirection);
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE
