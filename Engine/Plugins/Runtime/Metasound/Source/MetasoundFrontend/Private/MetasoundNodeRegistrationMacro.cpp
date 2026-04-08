// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundNodeRegistrationMacro.h"

#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundFrontend.h"

namespace Metasound::Frontend
{
	namespace NodeRegistrationPrivate
	{
		FNodeRegistryEntryBase::FNodeRegistryEntryBase(const Metasound::FNodeClassMetadata& InMetadata, const FModuleInfo& InOwningModuleInfo)
		: ClassMetadata(MakeShared<FNodeClassMetadata>(InMetadata))
		, FrontendClass(GenerateClass(InMetadata))
#if WITH_EDITORONLY_DATA
		, PluginName(InOwningModuleInfo.PluginName)
		, ModuleName(InOwningModuleInfo.ModuleName)
#endif
		{
		}

		const FMetasoundFrontendClass& FNodeRegistryEntryBase::GetFrontendClass() const
		{
			return FrontendClass;
		}

		TUniquePtr<INode> FNodeRegistryEntryBase::CreateNode(const FNodeInitData& InInitData) const 
		{
			return CreateNode(FNodeData{InInitData.InstanceName, InInitData.InstanceID, ClassMetadata->DefaultInterface});
		}

		const TSet<FMetasoundFrontendVersion>* FNodeRegistryEntryBase::GetImplementedInterfaces() const
		{
			return nullptr;
		}

		FVertexInterface FNodeRegistryEntryBase::GetDefaultVertexInterface() const
		{
			return ClassMetadata->DefaultInterface;
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> FNodeRegistryEntryBase::CreateFrontendNodeConfiguration() const
		{
			return TInstancedStruct<FMetaSoundFrontendNodeConfiguration>();
		}

		bool FNodeRegistryEntryBase::IsCompatibleNodeConfiguration(TConstStructView<FMetaSoundFrontendNodeConfiguration> InNodeConfiguration) const
		{
			// No node configuration supported for this node type, so only compatible if setting to invalid (null) configuration
			return !InNodeConfiguration.IsValid();
		}

		TSharedRef<const FNodeClassMetadata> FNodeRegistryEntryBase::GetNodeClassMetadata() const
		{
			return ClassMetadata;
		}
#if WITH_EDITORONLY_DATA
		FName FNodeRegistryEntryBase::GetPluginName() const
		{
			return PluginName;
		}

		FName FNodeRegistryEntryBase::GetModuleName() const
		{
			return ModuleName;
		}
#endif

		// This adapter class forwards the correct FBuilderOperatorParams
		// to the node's operator creation method. Many operator creation
		// methods downcast the supplied INode in `FBuilderOperatorParams`
		// and so it is required that it point to the correct runtime instance
		// when calling CreateOperator(...)
		class FDeprecatedNodeAPIFactory : public IOperatorFactory 
		{
		public:
			FDeprecatedNodeAPIFactory(TUniquePtr<INode> InNode)
			: Node(MoveTemp(InNode))
			{
				check(Node);
			}

			virtual ~FDeprecatedNodeAPIFactory() = default;

			virtual TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults) override
			{
				FBuildOperatorParams ForwardParams 
				{
					*Node,  // Point to correct INode instance
					InParams.OperatorSettings,
					InParams.InputData,
					InParams.Environment,
					InParams.Builder,
					InParams.GraphRenderCost
				};
				return Node->GetDefaultOperatorFactory()->CreateOperator(ForwardParams, OutResults);
			}
		private:
			TUniquePtr<INode> Node;
		};

		FDeprecatedNodeAPIAdapterBase::FDeprecatedNodeAPIAdapterBase(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata, TUniquePtr<INode> InNode)
		: FBasicNode(MoveTemp(InNodeData), MoveTemp(InClassMetadata))
		, Factory(MakeShared<FDeprecatedNodeAPIFactory>(MoveTemp(InNode)))
		{
		}

		FOperatorFactorySharedRef FDeprecatedNodeAPIAdapterBase::GetDefaultOperatorFactory() const 
		{
			return Factory;
		}

		bool RegisterNodeInternal(TUniquePtr<INodeClassRegistryEntry>&& InEntry)
		{
			Frontend::FNodeRegistryKey Key = INodeClassRegistry::Get()->RegisterNode(MoveTemp(InEntry));
			const bool bSuccessfullyRegisteredNode = Key.IsValid();
			ensureAlwaysMsgf(bSuccessfullyRegisteredNode, TEXT("Registering node class failed. Please check the logs."));

			return bSuccessfullyRegisteredNode;
		}

	}

	bool UnregisterNode(const FNodeClassRegistryKey& InRegistryKey, const FModuleInfo& InModuleInfo)
	{
		INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();

#if WITH_EDITORONLY_DATA && !UE_BUILD_SHIPPING
		if (Registry.IsNodeRegistered(InRegistryKey))
		{
			/** Check that the module info used to register the node matches the module
			* info that is used to unregister the node. */
			const FName ExpectedPlugin = Registry.GetOwningPluginName(InRegistryKey);
			const FName ExpectedModule = Registry.GetOwningModuleName(InRegistryKey);
			const bool bIsMatchingModuleInfo = (InModuleInfo.PluginName == ExpectedPlugin) && (InModuleInfo.ModuleName == ExpectedModule);

			UE_CLOG(!bIsMatchingModuleInfo, LogMetaSound, Error, TEXT("Owning Module Info does not match between registration and unregistration of node %s. Expected unregistration to come from plugin %s and module %s, but encountered it from plugin %s and module %s"), *InRegistryKey.ToString(), *ExpectedPlugin.ToString(), *ExpectedModule.ToString(), *InModuleInfo.PluginName.ToString(), *InModuleInfo.ModuleName.ToString());
		}
#endif

		return Registry.UnregisterNode(InRegistryKey);
	}

	bool UnregisterNode(const FNodeClassMetadata& InMetadata, const FModuleInfo& InModuleInfo)
	{
		return UnregisterNode(FNodeClassRegistryKey(InMetadata), InModuleInfo);
	}
}
