// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundNodeConfigurationInline.h"

#include "MetasoundBuilderBase.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "MetasoundEditor"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Editor::NodeConfigurationInline
{
	namespace NodeConfigurationInlinePrivate
	{
		using FEditFunction = TFunctionRef<bool(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>&, const FMetasoundFrontendClass&)>;

		// Applies InEdit inside the caller's transaction.
		bool ApplyEdit(UMetasoundEditorGraphNode& InNode, FEditFunction InEdit)
		{
			FMetaSoundFrontendDocumentBuilder& DocBuilder = InNode.GetBuilderChecked().GetBuilder();
			if (!DocBuilder.GetIsGraphEditable())
			{
				return false;
			}

			const FGuid NodeID = InNode.GetNodeID();
			const FMetaSoundFrontendDocumentBuilder& ConstBuilder = InNode.GetBuilderChecked().GetConstBuilder();
			const FMetasoundFrontendNode* Node = ConstBuilder.FindNode(NodeID);
			const FMetasoundFrontendClass* Class = Node ? ConstBuilder.FindDependency(Node->ClassID) : nullptr;
			// The const overload returns a view. The non-const overload returns a copy, and a view would outlive the copy.
			const TConstStructView<FMetaSoundFrontendNodeConfiguration> Current = ConstBuilder.FindNodeConfiguration(NodeID);
			if (!Class || !Current.IsValid())
			{
				return false;
			}

			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Edited(Current);
			if (!InEdit(Edited, *Class))
			{
				return false;
			}

			InNode.GetMetasoundChecked().Modify();
			return DocBuilder.SetNodeConfiguration(NodeID, MoveTemp(Edited));
		}

		bool ApplyInTransaction(UMetasoundEditorGraphNode& InNode, const FText& InTransactionText, FEditFunction InEdit)
		{
			FScopedTransaction Transaction(InTransactionText);
			if (!ApplyEdit(InNode, InEdit))
			{
				Transaction.Cancel();
				return false;
			}
			return true;
		}

		const FMetaSoundDynamicInterfaceNodeConfiguration* FindDynamicConfiguration(const UMetasoundEditorGraphNode& InNode, const FMetasoundFrontendClass*& OutClass)
		{
			const FMetaSoundFrontendDocumentBuilder& Builder = InNode.GetBuilderChecked().GetConstBuilder();
			const FMetasoundFrontendNode* Node = Builder.FindNode(InNode.GetNodeID());
			OutClass = Node ? Builder.FindDependency(Node->ClassID) : nullptr;
			return OutClass ? Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>() : nullptr;
		}

		bool FindClassInterface(const FMetasoundFrontendClass& InClass, FClassInterface& OutClassInterface)
		{
			return Frontend::INodeClassRegistry::GetChecked().FindClassInterface(Frontend::FNodeClassRegistryKey(InClass.Metadata), OutClassInterface);
		}

		struct FVariantTarget
		{
			const FMetasoundFrontendClass* Class = nullptr;
			const FMetasoundFrontendNode* Node = nullptr;
			FVertexName VertexName;
			EVertexDirection VertexDirection = EVertexDirection::Input;
			FName Selection;
		};

		// The node, its class and a vertex the variant types. The data type API edits a variant through any of its vertices.
		TOptional<FVariantTarget> FindVariantTarget(const UMetasoundEditorGraphNode& InNode, FName InVariantName)
		{
			const FMetaSoundFrontendDocumentBuilder& Builder = InNode.GetBuilderChecked().GetConstBuilder();
			const FMetasoundFrontendNode* Node = Builder.FindNode(InNode.GetNodeID());
			const FMetasoundFrontendClass* Class = Node ? Builder.FindDependency(Node->ClassID) : nullptr;
			const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = Node ? Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>() : nullptr;
			FClassInterface ClassInterface;
			if (!Class || !Configuration || !FindClassInterface(*Class, ClassInterface))
			{
				return { };
			}

			auto FindVertex = [&ClassInterface, InVariantName](const TArray<FMetasoundFrontendVertex>& InVertices, EVertexDirection InDirection) -> const FMetasoundFrontendVertex*
			{
				return InVertices.FindByPredicate([&ClassInterface, InVariantName, InDirection](const FMetasoundFrontendVertex& InVertex)
				{
					const FVariantDescription* Variant = ClassInterface.FindVariantDescription(InVertex.Name, InDirection);
					return Variant && Variant->VariantName == InVariantName;
				});
			};

			EVertexDirection Direction = EVertexDirection::Input;
			const FMetasoundFrontendVertex* Vertex = FindVertex(Node->Interface.Inputs, EVertexDirection::Input);
			if (!Vertex)
			{
				Direction = EVertexDirection::Output;
				Vertex = FindVertex(Node->Interface.Outputs, EVertexDirection::Output);
			}
			if (!Vertex)
			{
				return { };
			}

			const FName* Selection = Configuration->VariantSelections.Find(InVariantName);
			return FVariantTarget { Class, Node, Vertex->Name, Direction, Selection ? *Selection : FName() };
		}
	} // namespace NodeConfigurationInlinePrivate

	bool EditConfiguration(UMetasoundEditorGraphNode& InNode, const FText& InTransactionText,
		TFunctionRef<bool(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>&)> InEdit)
	{
		return NodeConfigurationInlinePrivate::ApplyInTransaction(InNode, InTransactionText,
			[&InEdit](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration, const FMetasoundFrontendClass&)
			{
				return InEdit(InOutConfiguration);
			});
	}

	bool SetSubInterfaceCount(UMetasoundEditorGraphNode& InNode, FName InSubInterfaceName, uint32 InCount)
	{
		using namespace NodeConfigurationInlinePrivate;

		const FMetasoundFrontendClass* Class = nullptr;
		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = FindDynamicConfiguration(InNode, Class);
		FClassInterface ClassInterface;
		if (!Configuration || !FindClassInterface(*Class, ClassInterface))
		{
			return false;
		}

		const FSubInterfaceDescription* Description = ClassInterface.GetSubInterfaceDescriptions().FindByPredicate([InSubInterfaceName](const FSubInterfaceDescription& InDescription)
		{
			return InDescription.SubInterfaceName == InSubInterfaceName;
		});
		if (!Description)
		{
			return false;
		}

		const uint32 NewCount = FMath::Clamp(InCount, Description->Min, Description->Max);
		if (NewCount == Configuration->GetSubInterfaceCount(*Class, InSubInterfaceName))
		{
			return false;
		}

		return ApplyInTransaction(InNode, FText::Format(LOCTEXT("InlineSetSubInterfaceCount", "Set {0} Count to {1}"), FText::FromName(InSubInterfaceName), NewCount),
			[InSubInterfaceName, NewCount](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration, const FMetasoundFrontendClass& InClass)
			{
				FMetaSoundDynamicInterfaceNodeConfiguration* Edited = InOutConfiguration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
				return Edited && Edited->TrySetSubInterfaceCount(InClass, InSubInterfaceName, NewCount);
			});
	}

	bool AddSubInterfaceInstance(UMetasoundEditorGraphNode& InNode, FName InSubInterfaceName)
	{
		const FMetasoundFrontendClass* Class = nullptr;
		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = NodeConfigurationInlinePrivate::FindDynamicConfiguration(InNode, Class);
		if (!Configuration)
		{
			return false;
		}

		const uint32 NewCount = Configuration->GetSubInterfaceCount(*Class, InSubInterfaceName) + 1;
		return Configuration->CanSetSubInterfaceCount(*Class, InSubInterfaceName, NewCount) && SetSubInterfaceCount(InNode, InSubInterfaceName, NewCount);
	}

	bool RemoveSubInterfaceInstance(UMetasoundEditorGraphNode& InNode, FName InSubInterfaceName)
	{
		const FMetasoundFrontendClass* Class = nullptr;
		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = NodeConfigurationInlinePrivate::FindDynamicConfiguration(InNode, Class);
		if (!Configuration)
		{
			return false;
		}

		const uint32 Count = Configuration->GetSubInterfaceCount(*Class, InSubInterfaceName);
		return Count > 0 && Configuration->CanSetSubInterfaceCount(*Class, InSubInterfaceName, Count - 1) && SetSubInterfaceCount(InNode, InSubInterfaceName, Count - 1);
	}

	bool CanSetVariantSelection(const UMetasoundEditorGraphNode& InNode, FName InVariantName, FName InDataType)
	{
		const TOptional<NodeConfigurationInlinePrivate::FVariantTarget> Target = NodeConfigurationInlinePrivate::FindVariantTarget(InNode, InVariantName);
		return Target && Target->Node->Configuration.Get().CanSetVertexDataType(*Target->Class, *Target->Node, Target->VertexName, Target->VertexDirection, InDataType);
	}

	bool SetVariantSelection(UMetasoundEditorGraphNode& InNode, FName InVariantName, FName InDataType)
	{
		const TOptional<NodeConfigurationInlinePrivate::FVariantTarget> Target = NodeConfigurationInlinePrivate::FindVariantTarget(InNode, InVariantName);
		if (!Target || Target->Selection == InDataType || !CanSetVariantSelection(InNode, InVariantName, InDataType))
		{
			return false;
		}

		// The node stays valid until SetNodeConfiguration, which runs after the edit returns.
		return NodeConfigurationInlinePrivate::ApplyInTransaction(InNode,
			FText::Format(LOCTEXT("InlineSetVariantSelection", "Set {0} Type to {1}"), FText::FromName(InVariantName), FText::FromName(InDataType)),
			[&Target, InDataType](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration, const FMetasoundFrontendClass& InClass)
			{
				return InOutConfiguration.GetMutable().TrySetVertexDataType(InClass, *Target->Node, Target->VertexName, Target->VertexDirection, InDataType);
			});
	}
} // namespace Metasound::Editor::NodeConfigurationInline

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE
