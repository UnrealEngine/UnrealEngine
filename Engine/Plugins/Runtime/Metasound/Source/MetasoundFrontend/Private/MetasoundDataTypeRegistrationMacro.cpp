// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundDataTypeRegistrationMacro.h"

namespace Metasound::Frontend
{
	namespace MetasoundDataTypeRegistrationPrivate
	{
		void UnregisterSendAndReceiveNodes(const FName& InDataTypeName, const FModuleInfo& InModuleInfo)
		{
			UnregisterNode(SendNodePrivate::CreateNodeClassRegistryKey(InDataTypeName), InModuleInfo);
			UnregisterNode(ReceiveNodePrivate::CreateNodeClassRegistryKey(InDataTypeName), InModuleInfo);
		}

		void UnregisterAutoConverterNode(INodeClassRegistry& InRegistry, const FName& InFromDataTypeName, const FName& InToDataTypeName, const FModuleInfo& InModuleInfo)
		{
			const Metasound::Frontend::FNodeClassRegistryKey Key = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(InFromDataTypeName, InToDataTypeName);

			if (InRegistry.IsNodeRegistered(Key))
			{
				UnregisterNode(Key, InModuleInfo);
			}
			InRegistry.UnregisterConversionNode(FConverterNodeClassRegistryKey{InFromDataTypeName, InToDataTypeName}, Key);
		}

		void UnregisterAutoConverterNodes(const FName& InDataTypeName, const FModuleInfo& InModuleInfo)
		{
			INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
			// Conversions to this data type:
			UnregisterAutoConverterNode(Registry, GetMetasoundDataTypeName<bool>(), InDataTypeName, InModuleInfo);
			UnregisterAutoConverterNode(Registry, GetMetasoundDataTypeName<int32>(), InDataTypeName,  InModuleInfo);
			UnregisterAutoConverterNode(Registry, GetMetasoundDataTypeName<float>(), InDataTypeName, InModuleInfo);
			UnregisterAutoConverterNode(Registry, GetMetasoundDataTypeName<FString>(), InDataTypeName, InModuleInfo);

			// Conversions from this data type:
			UnregisterAutoConverterNode(Registry, InDataTypeName, GetMetasoundDataTypeName<bool>(), InModuleInfo);
			UnregisterAutoConverterNode(Registry, InDataTypeName, GetMetasoundDataTypeName<int32>(), InModuleInfo);
			UnregisterAutoConverterNode(Registry, InDataTypeName, GetMetasoundDataTypeName<float>(), InModuleInfo);
			UnregisterAutoConverterNode(Registry, InDataTypeName, GetMetasoundDataTypeName<FString>(), InModuleInfo);
		}
		// This mirrors the old behavior.
		// Anything that doesn't init the Class metadata (i.e. not parseable or not constructor types) should just get a default constructed
		// class
		static FMetasoundFrontendClass GenerateClassOrEmpty(const TSharedPtr<const FNodeClassMetadata>& InClassMetadata, EMetasoundFrontendClassType InClassType)
		{
			if (InClassMetadata.IsValid())
			{
				return Metasound::Frontend::GenerateClass(*InClassMetadata, InClassType);
			}

			return FMetasoundFrontendClass();
		}

		// Base registry entry for any data type
		FDataTypeRegistryEntryBase::FDataTypeRegistryEntryBase(const Frontend::FDataTypeRegistryInfo& Info, const TSharedPtr<Frontend::IEnumDataTypeInterface>& EnumInterface)
			: Info(Info), EnumInterface(EnumInterface)
		{
		}

		FDataTypeRegistryEntryBase::~FDataTypeRegistryEntryBase() {}

		const Frontend::FDataTypeRegistryInfo& FDataTypeRegistryEntryBase::GetDataTypeInfo() const
		{
			return Info;
		}

		TSharedPtr<const Frontend::IEnumDataTypeInterface> FDataTypeRegistryEntryBase::GetEnumInterface() const
		{
			return EnumInterface;
		}

		TSharedPtr<IPolymorphicDataTypeInterface> FDataTypeRegistryEntryBase::GetPolymorphicInterface() const
		{
			return PolymorphicInterface;
		}
		
		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendInputClass() const
		{
			return GenerateClassOrEmpty(InputClassMetadata, EMetasoundFrontendClassType::Input);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetInputClassMetadata() const
		{
			return InputClassMetadata;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendConstructorInputClass() const
		{
			return GenerateClassOrEmpty(ConstructorInputClassMetadata, EMetasoundFrontendClassType::Input);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetConstructorInputClassMetadata() const
		{
			return ConstructorInputClassMetadata;
		}

		const FMetasoundFrontendClass& FDataTypeRegistryEntryBase::GetFrontendLiteralClass() const
		{
			return LiteralClass;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendOutputClass() const
		{
			return GenerateClassOrEmpty(OutputClassMetadata, EMetasoundFrontendClassType::Output);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetOutputClassMetadata() const
		{
			return OutputClassMetadata;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendConstructorOutputClass() const
		{
			return GenerateClassOrEmpty(ConstructorOutputClassMetadata, EMetasoundFrontendClassType::Output);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetConstructorOutputClassMetadata() const
		{
			return ConstructorOutputClassMetadata;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendVariableClass() const
		{
			return GenerateClassOrEmpty(VariableClassMetadata, EMetasoundFrontendClassType::Variable);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetVariableClassMetadata() const
		{
			return VariableClassMetadata;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendVariableMutatorClass() const
		{
			return GenerateClassOrEmpty(VariableMutatorClassMetadata, EMetasoundFrontendClassType::VariableMutator);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetVariableMutatorClassMetadata() const
		{
			return VariableMutatorClassMetadata;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendVariableAccessorClass() const
		{
			return GenerateClassOrEmpty(VariableAccessorClassMetadata, EMetasoundFrontendClassType::VariableAccessor);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetVariableAccessorClassMetadata() const
		{
			return VariableAccessorClassMetadata;
		}

		FMetasoundFrontendClass FDataTypeRegistryEntryBase::GetFrontendVariableDeferredAccessorClass() const
		{
			return GenerateClassOrEmpty(VariableDeferredAccessorClassMetadata, EMetasoundFrontendClassType::VariableDeferredAccessor);
		}

		TSharedPtr<const FNodeClassMetadata> FDataTypeRegistryEntryBase::GetVariableDeferredAccessorClassMetadata() const
		{
			return VariableDeferredAccessorClassMetadata;
		}

		const Frontend::IParameterAssignmentFunction& FDataTypeRegistryEntryBase::GetRawAssignmentFunction() const
		{
			return RawAssignmentFunction;
		}

		Frontend::FLiteralAssignmentFunction FDataTypeRegistryEntryBase::GetLiteralAssignmentFunction() const
		{
			return LiteralAssignmentFunction;
		}

		TUniquePtr<INode> FDataTypeRegistryEntryBase::CreateOutputNode(FNodeData InNodeData) const
		{
			if (OutputClassMetadata)
			{
				const FOutputVertexInterface& Outputs = InNodeData.Interface.GetOutputInterface();
				if (ensure(Outputs.Num() == 1))
				{
					const FVertexName& VertexName = Outputs.At(0).VertexName;
					return MakeUnique<FOutputNode>(VertexName, MoveTemp(InNodeData), OutputClassMetadata.ToSharedRef());
				}
			}

			return TUniquePtr<INode>(nullptr);
		}
			
		TUniquePtr<INode> FDataTypeRegistryEntryBase::CreateConstructorOutputNode(FNodeData InNodeData) const
		{
			if (ConstructorOutputClassMetadata)
			{
				const FOutputVertexInterface& Outputs = InNodeData.Interface.GetOutputInterface();
				if (ensure(Outputs.Num() == 1))
				{
					const FVertexName& VertexName = Outputs.At(0).VertexName;
					return MakeUnique<FOutputNode>(VertexName, MoveTemp(InNodeData), ConstructorOutputClassMetadata.ToSharedRef());
				}
			}
			return TUniquePtr<INode>(nullptr);
		}

		FORCENOINLINE void FDataTypeRegistryEntryBase::InitNodeClassesBase(
			const FNodeClassMetadata& InInputClassMetadata,
			const FNodeClassMetadata& InOutputClassMetadata,
			const FNodeClassMetadata& InLiteralPrototypeMetadata,
			const FNodeClassMetadata& InVariableClassMetadata,
			const FNodeClassMetadata& InVariableMutatorClassMetadata,
			const FNodeClassMetadata& InVariableAccessorClassMetadata,
			const FNodeClassMetadata& InVariableDeferredAccessorClassMetadata
		)
		{
			this->InputClassMetadata = MakeShared<FNodeClassMetadata>(InInputClassMetadata);
			this->OutputClassMetadata = MakeShared<FNodeClassMetadata>(InOutputClassMetadata);

			this->LiteralClass = Metasound::Frontend::GenerateClass(InLiteralPrototypeMetadata, EMetasoundFrontendClassType::Literal);

			this->VariableClassMetadata = MakeShared<FNodeClassMetadata>(InVariableClassMetadata);
			this->VariableMutatorClassMetadata = MakeShared<FNodeClassMetadata>(InVariableMutatorClassMetadata);
			this->VariableAccessorClassMetadata = MakeShared<FNodeClassMetadata>(InVariableAccessorClassMetadata);
			this->VariableDeferredAccessorClassMetadata = MakeShared<FNodeClassMetadata>(InVariableDeferredAccessorClassMetadata);
		}

		FORCENOINLINE void FDataTypeRegistryEntryBase::InitNodeClassesBaseConstructor(
			const FNodeClassMetadata& InConstructorInputClassMetadata,
			const FNodeClassMetadata& InConstructorOutputClassMetadata
		)
		{
			this->ConstructorInputClassMetadata = MakeShared<FNodeClassMetadata>(InConstructorInputClassMetadata);
			this->ConstructorOutputClassMetadata = MakeShared<FNodeClassMetadata>(InConstructorOutputClassMetadata);
		}

		bool UnregisterDataTypeWithFrontendInternal(const FName& InDataTypeName, const FModuleInfo& InModuleInfo)
		{
			UnregisterSendAndReceiveNodes(InDataTypeName, InModuleInfo);
			UnregisterAutoConverterNodes(InDataTypeName, InModuleInfo);
#if WITH_EDITORONLY_DATA
			// Paired with RegisterEnumConverterNodeUpdateTransforms in RegisterDataType. Removing a
			// transform that was never registered (this type is not an enum) is a no-op, so the
			// enum-ness of the type does not need re-deriving here.
			Frontend::UnregisterEnumConverterNodeUpdateTransforms(InDataTypeName);
#endif // WITH_EDITORONLY_DATA
			return Frontend::IDataTypeRegistry::Get().UnregisterDataType(InDataTypeName);
		}

	}
}
