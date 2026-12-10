// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundEnumNodeUpdateTransform.h"

#if WITH_EDITORONLY_DATA

#include "MetasoundAutoConverterNode.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendNodeUpdateTransform.h"
#include "MetasoundLog.h"
#include "MetasoundPrimitives.h"
#include "StructUtils/InstancedStruct.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Frontend
{
	namespace EnumNodeUpdatePrivate
	{
		/** Moves a captured connection from the vertex name the old node used to the name the
		 *  replacement uses. Connections are reapplied by vertex name, and the generated converters
		 *  named their pins after the data types they converted between.
		 */
		template<typename TConnectionMap>
		void RekeyConnection(TConnectionMap& InOutConnections, const FName InOldName, const FName InNewName)
		{
			if (InOldName == InNewName)
			{
				return;
			}

			typename TConnectionMap::ValueType Info;
			if (InOutConnections.RemoveAndCopyValue(InOldName, Info))
			{
				// Name is reported back as a disconnected pin, so it has to travel with the entry.
				Info.Name = InNewName;
				InOutConnections.Add(InNewName, MoveTemp(Info));
			}
		}

		/** Replaces one generated enum converter with the equivalent generic node: re-keys the pins,
		 *  and for the int -> enum direction supplies the node configuration that names the concrete
		 *  enum, since that node has no fixed output type of its own.
		 */
		class FEnumConverterNodeUpdateTransform final : public FBaseNodeUpdateTransform
		{
		public:
			FEnumConverterNodeUpdateTransform(
				const FNodeClassRegistryKey& InNewNodeClassKey,
				const FName InOldInputVertexName,
				const FName InOldOutputVertexName,
				const FName InConcreteEnumType)
				: FBaseNodeUpdateTransform(InNewNodeClassKey)
				, OldInputVertexName(InOldInputVertexName)
				, OldOutputVertexName(InOldOutputVertexName)
				, ConcreteEnumType(InConcreteEnumType)
			{
			}

			virtual bool ShouldAutoApply() const override
			{
				// Checked here rather than at registration time. Registration order within a module
				// is unspecified, so an enum declared alongside the generic nodes can register its
				// transform before they exist; by apply time the answer is stable. A licensee that
				// strips the generic nodes still gets the old behaviour - converters left alone.
				const INodeClassRegistry* Registry = INodeClassRegistry::Get();
				return Registry && Registry->IsNodeRegistered(GetNewNodeClassKey());
			}

			virtual FNodeUpdateTransformData CreateNodeUpdateTransformData(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, const FGuid* InPageID) const override
			{
				FNodeUpdateTransformData Data = FBaseNodeUpdateTransform::CreateNodeUpdateTransformData(InBuilder, InNodeID, InPageID);

				RekeyConnection(Data.NodeReplacementData.InputConnections, OldInputVertexName, EnumConversion::GetInputVertexName());
				RekeyConnection(Data.NodeReplacementData.OutputConnections, OldOutputVertexName, EnumConversion::GetOutputVertexName());

				if (!ConcreteEnumType.IsNone())
				{
					// Applied before the edges are reattached, and SetNodeConfiguration regenerates the
					// node interface, so the output vertex is the concrete enum by the time the
					// downstream connection is validated.
					FMetasoundEnumConversion Configuration;
					Configuration.EnumType = ConcreteEnumType;
					Data.NodeReplacementData.Configuration = TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetasoundEnumConversion>(MoveTemp(Configuration));
				}

				return Data;
			}

		private:
			FName OldInputVertexName;
			FName OldOutputVertexName;
			FName ConcreteEnumType;
		};
	}

	void RegisterEnumConverterNodeUpdateTransforms(const FName& InEnumDataTypeName)
	{
		using namespace EnumNodeUpdatePrivate;

		INodeClassRegistry* NodeRegistry = INodeClassRegistry::Get();
		if (!NodeRegistry)
		{
			return;
		}

		const FName Int32TypeName = GetMetasoundDataTypeName<int32>();

		// Registered unconditionally; whether the generic nodes exist is decided in ShouldAutoApply.
		const FNodeClassRegistryKey IntToEnumKey = EnumConversion::GetIntToEnumNodeClassKey();
		const FNodeClassRegistryKey EnumToIntKey = EnumConversion::GetEnumToIntNodeClassKey();

		// int32 -> Enum:Foo. Needs the configuration to know which enum to produce.
		{
			const FNodeClassRegistryKey OldKey = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(Int32TypeName, InEnumDataTypeName);
			NodeRegistry->RegisterCustomNodeUpdateTransform(
				OldKey.ClassName,
				OldKey.Version.Major,
				MakeShared<FEnumConverterNodeUpdateTransform>(IntToEnumKey, Int32TypeName, InEnumDataTypeName, InEnumDataTypeName));
		}

		// Enum:Foo -> int32. The generic node reads through the polymorphic base, so no configuration.
		{
			const FNodeClassRegistryKey OldKey = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(InEnumDataTypeName, Int32TypeName);
			NodeRegistry->RegisterCustomNodeUpdateTransform(
				OldKey.ClassName,
				OldKey.Version.Major,
				MakeShared<FEnumConverterNodeUpdateTransform>(EnumToIntKey, InEnumDataTypeName, Int32TypeName, NAME_None));
		}
	}

	void UnregisterEnumConverterNodeUpdateTransforms(const FName& InEnumDataTypeName)
	{
		INodeClassRegistry* NodeRegistry = INodeClassRegistry::Get();
		if (!NodeRegistry)
		{
			return;
		}

		const FName Int32TypeName = GetMetasoundDataTypeName<int32>();

		const FNodeClassRegistryKey IntToEnumOldKey = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(Int32TypeName, InEnumDataTypeName);
		NodeRegistry->UnregisterCustomNodeUpdateTransform(IntToEnumOldKey.ClassName, IntToEnumOldKey.Version.Major);

		const FNodeClassRegistryKey EnumToIntOldKey = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(InEnumDataTypeName, Int32TypeName);
		NodeRegistry->UnregisterCustomNodeUpdateTransform(EnumToIntOldKey.ClassName, EnumToIntOldKey.Version.Major);
	}
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_EDITORONLY_DATA
