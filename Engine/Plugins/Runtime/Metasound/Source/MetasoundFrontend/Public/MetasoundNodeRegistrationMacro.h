// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MetasoundBasicNode.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundLog.h"
#include "MetasoundNodeInterface.h"

#include "Traits/MetasoundNodeConstructorTraits.h"
#include "Traits/MetasoundNodeStaticMemberTraits.h"

namespace Metasound::Frontend
{
	namespace NodeRegistrationPrivate
	{
		// Utilize base class to reduce template bloat in TNodeRegistryEntry
		class METASOUNDFRONTEND_API FNodeRegistryEntryBase : public INodeClassRegistryEntry
		{
		public:
			FNodeRegistryEntryBase(const Metasound::FNodeClassMetadata& InMetadata);

			virtual ~FNodeRegistryEntryBase() = default;

			virtual const FNodeClassInfo& GetClassInfo() const override;

			virtual const FMetasoundFrontendClass& GetFrontendClass() const override;

			// Unhide CreateNode overloads which exist on INodeClassRegistryEntry
			using INodeClassRegistryEntry::CreateNode;

#if UE_METASOUND_ENABLE_5_6_NODE_REGISTRATION_DEPRECATION_WARNINGS
		UE_DEPRECATED(5.6, "Node classes should be constructed with FNodeData")
#endif
			virtual TUniquePtr<INode> CreateNode(const FNodeInitData& InInitData) const override;

			virtual const TSet<FMetasoundFrontendVersion>* GetImplementedInterfaces() const override;

			virtual FVertexInterface GetDefaultVertexInterface() const override;
			
			virtual bool IsNative() const override;

		protected:

			TSharedRef<const FNodeClassMetadata> GetNodeClassMetadata() const;
		private:

			TSharedRef<FNodeClassMetadata> ClassMetadata;
			FNodeClassInfo ClassInfo;
			FMetasoundFrontendClass FrontendClass;
		};

		template<typename TNodeType>
		class TNodeRegistryEntry : public FNodeRegistryEntryBase
		{
		public:
			// Expose FNodeRegistryEntryBase constructors. 
			using FNodeRegistryEntryBase::FNodeRegistryEntryBase;

			// Unhide CreateNode overloads which exist on INodeClassRegistryEntry
			using FNodeRegistryEntryBase::CreateNode;

			virtual TUniquePtr<INode> CreateNode(FNodeData InNodeData) const override
			{
				if constexpr(std::is_constructible_v<TNodeType, ::Metasound::FNodeData, TSharedRef<const FNodeClassMetadata>>)
				{
					// Prefer construction of nodes using (FNodeData, TShareRef<const FNodeClassMetadata>)
					return MakeUnique<TNodeType>(MoveTemp(InNodeData), GetNodeClassMetadata());
				}
				else if constexpr(std::is_constructible_v<TNodeType, ::Metasound::FNodeData>)
				{
					// Some node classes have FNodeClassMetadata declared as static members on
					// the node class and do not need a separate TSharedRef<const FNodeClassMetadata>. 
					return MakeUnique<TNodeType>(MoveTemp(InNodeData));
				}
				else
				{
					checkNoEntry();
					return nullptr;
				}
			}
		};

#if UE_METASOUND_ENABLE_5_6_NODE_REGISTRATION_DEPRECATION_WARNINGS
		template<typename T>
		UE_DEPRECATED(5.6, "Update the node's constructor to be of the form FMyNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata)")
		void TriggerDeprecatedNodeConstructorWarning() {}

		template<typename T>
		UE_DEPRECATED(5.6, "Update the node class to include 'static FNodeClassMetadata CreateNodeClassMetadata()`)")
		void TriggerMissingCreateNodeClassMetadataWarning() {}
#else
		// These only trigger deprecation if the macro UE_METASOUND_ENABLED_5_6_NODE_REGISTRATION_DEPRECATION_WARNINGS is true
		template<typename T>
		void TriggerDeprecatedNodeConstructorWarning() {}

		template<typename T>
		void TriggerMissingCreateNodeClassMetadataWarning() {}
#endif

		// Forward declare
		class FDeprecatedNodeAPIFactory;

		// FDeprecatedNodeAPIAdapterBase is used as a back compatible shim
		// for nodes which have not been updated to support the new APIs for node
		// registration.
		class METASOUNDFRONTEND_API FDeprecatedNodeAPIAdapterBase : public FBasicNode
		{
		protected:
			FDeprecatedNodeAPIAdapterBase(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata, TUniquePtr<INode> InNode);

		public:

			virtual ~FDeprecatedNodeAPIAdapterBase() = default;
			virtual FOperatorFactorySharedRef GetDefaultOperatorFactory() const override;

		private:

			TSharedRef<FDeprecatedNodeAPIFactory> Factory;
		};

		// TDeprecatedNodeAPIAdapter is used as a back compatible shim
		// for nodes which have not been updated to support the new APIs for node
		// registration.
		template<typename TNodeType>
		class TDeprecatedNodeAPIAdapter : public FDeprecatedNodeAPIAdapterBase
		{
		public:
			TDeprecatedNodeAPIAdapter(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata)
			: FDeprecatedNodeAPIAdapterBase(InNodeData, MoveTemp(InClassMetadata), MakeUnique<TNodeType>(FNodeInitData{InNodeData.Name, InNodeData.ID}))
			{
				if constexpr(TIsOnlyDeprecatedNodeConstructorProvided<TNodeType>::Value)
				{
					TriggerDeprecatedNodeConstructorWarning<TNodeType>();
				}
			}
		};

	}


	template <typename TNodeType>
	bool RegisterNode(const Metasound::FNodeClassMetadata& InMetadata)
	{
		using namespace NodeRegistrationPrivate;
		if constexpr (TIsOnlyDeprecatedNodeConstructorProvided<TNodeType>::Value)
		{
			return RegisterNode<TDeprecatedNodeAPIAdapter<TNodeType>>(InMetadata);
		}
		else
		{
			// if we reenter this code (because DECLARE_METASOUND_DATA_REFERENCE_TYPES was called twice with the same type),
			// we catch it here.
			static bool bAlreadyRegisteredThisDataType = false;
			if (bAlreadyRegisteredThisDataType)
			{
				UE_LOG(LogMetaSound, Display, TEXT("Tried to call METASOUND_REGISTER_NODE twice with the same class. ignoring the second call. Likely because METASOUND_REGISTER_NODE is in a header that's used in multiple modules. Consider moving it to a private header or cpp file."));
				return false;
			}

			bAlreadyRegisteredThisDataType = true;


			Frontend::FNodeRegistryKey Key = FMetasoundFrontendRegistryContainer::Get()->RegisterNode(MakeUnique<TNodeRegistryEntry<TNodeType>>(InMetadata));
			const bool bSuccessfullyRegisteredNode = Key.IsValid();
			ensureAlwaysMsgf(bSuccessfullyRegisteredNode, TEXT("Registering node class failed. Please check the logs."));

			return bSuccessfullyRegisteredNode;
		}
	}

	template <typename TNodeType>
	bool RegisterNode()
	{
		if constexpr(TIsCreateNodeClassMetadataDeclared<TNodeType>::Value)
		{
			return RegisterNode<TNodeType>(TNodeType::CreateNodeClassMetadata());
		}
		else
		{
			using namespace NodeRegistrationPrivate;
			TriggerMissingCreateNodeClassMetadataWarning<TNodeType>();
			// Register a node using a prototype node.
			FNodeInitData InitData;
			TUniquePtr<Metasound::INode> Node = MakeUnique<TNodeType>(InitData);
			return RegisterNode<TNodeType>(Node->GetMetadata());
		}
	}
}

namespace Metasound
{
	// Utility class to ensure that a node class can use the constructor the frontend uses.
	template <typename NodeClass>
	struct UE_DEPRECATED(5.6, "Use std::is_constructible<T, FNodeInitData> instead") ConstructorTakesNodeInitData 
	{

		// Use SFINAE trick to see if we have a valid constructor:
		template<typename T>
		static uint16 TestForConstructor(decltype(T(::Metasound::FNodeInitData()))*);

		template<typename T>
		static uint8 TestForConstructor(...);

		static const bool Value = sizeof(TestForConstructor<NodeClass>(nullptr)) == sizeof(uint16);
	};

	template<typename T>
	UE_DEPRECATED(5.6, "Use Frontend::RegisterNode()")
	bool RegisterNodeWithFrontend()
	{
		return Frontend::RegisterNode<T>();
	}

	template<typename T>
	UE_DEPRECATED(5.6, "Use Frontend::RegisterNode(const Metasound::FNodeClassMetadata&)")
	bool RegisterNodeWithFrontend(const Metasound::FNodeClassMetadata& InMetadata)
	{
		return Frontend::RegisterNode<T>(InMetadata);
	}
}

#define METASOUND_REGISTER_NODE(NodeClass, ...) \
	 static_assert(std::is_base_of<::Metasound::INodeBase, NodeClass>::value, "To be registered as a  Metasound Node," #NodeClass "need to be a derived class from Metasound::INodeBase, Metasound::INode, or Metasound::FNode."); \
	 static_assert(::Metasound::TIsNodeConstructorSupported<NodeClass>::Value, "In order to be registered as a Metasound Node, " #NodeClass " needs to implement the following public constructor: " #NodeClass "(Metasound::FNodeData InNodeData);"); \
	 static bool bSuccessfullyRegistered##NodeClass  = ::Metasound::Frontend::INodeClassRegistry::Get()->EnqueueInitCommand([](){ ::Metasound::Frontend::RegisterNode<NodeClass>(__VA_ARGS__); }); // This static bool is useful for debugging, but also is the only way the compiler will let us call this function outside of an expression.

/*
Macros to help define various FText node fields.
*/
#if WITH_EDITOR
#define METASOUND_LOCTEXT(KEY, NAME_TEXT) LOCTEXT(KEY, NAME_TEXT)
#define METASOUND_LOCTEXT_FORMAT(KEY, NAME_TEXT, ...) FText::Format(LOCTEXT(KEY, NAME_TEXT), __VA_ARGS__)
#else 
#define METASOUND_LOCTEXT(KEY, NAME_TEXT) FText::GetEmpty()
#define METASOUND_LOCTEXT_FORMAT(KEY, NAME_TEXT, ...) FText::GetEmpty()
#endif // WITH_EDITOR
