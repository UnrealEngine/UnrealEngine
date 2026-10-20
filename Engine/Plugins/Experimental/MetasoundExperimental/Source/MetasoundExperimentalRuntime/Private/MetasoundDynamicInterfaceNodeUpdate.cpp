// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundDynamicInterfaceNodeUpdate.h"

#if WITH_EDITOR

#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Containers/UnrealString.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendQuery.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundLog.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundVertex.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Experimental::DynamicInterface
{
	namespace NodeUpdatePrivate
	{
		// Rekeys by remapped name, and updates the name each entry carries so the engine's dropped-connection
		// logging reports the vertex the replacement has. Two entries landing on one name lose an edge.
		template <typename FConnectionInfoType>
		void RemapConnections(TMap<FName, FConnectionInfoType>& InOutConnections, const TMap<FName, FName>& InRemap,
			const TCHAR* InDirection, const Metasound::Frontend::FNodeClassRegistryKey& InNewClassKey)
		{
			if (InRemap.IsEmpty())
			{
				return;
			}

			// Fixed order so a collision drops the same edge on every machine.
			TArray<FName> SourceNames;
			InOutConnections.GenerateKeyArray(SourceNames);
			SourceNames.Sort([&InRemap](const FName& InLHS, const FName& InRHS)
			{
				const bool bIsLHSRemapped = InRemap.Contains(InLHS);
				if (bIsLHSRemapped != InRemap.Contains(InRHS))
				{
					return !bIsLHSRemapped;
				}

				return FNameLexicalLess()(InLHS, InRHS);
			});

			TMap<FName, FConnectionInfoType> Remapped;
			Remapped.Reserve(InOutConnections.Num());

			for (const FName& SourceName : SourceNames)
			{
				const FName* NewName = InRemap.Find(SourceName);
				const FName TargetName = NewName ? *NewName : SourceName;

				if (Remapped.Contains(TargetName))
				{
					UE_LOGF(LogMetaSound, Error,
						"MetaSound node update to '%ls' maps %ls vertex '%ls' onto '%ls', which another vertex "
						"already resolves to. '%ls' and anything connected to it will be dropped.",
						*InNewClassKey.ToString(), InDirection, *SourceName.ToString(), *TargetName.ToString(),
						*SourceName.ToString());

					continue;
				}

				FConnectionInfoType& Connection = InOutConnections[SourceName];
				Connection.Name = TargetName;
				Remapped.Add(TargetName, MoveTemp(Connection));
			}

			InOutConnections = MoveTemp(Remapped);
		}

		// Highest minor version registered for the spec's replacement class and major, or invalid.
		static Metasound::Frontend::FNodeClassRegistryKey ResolveNewNodeClassKey(const FNodeUpdateSpec& InSpec)
		{
			using namespace Metasound::Frontend;

			FMetaSoundClassInfo RegistryClassInfo;
			if (ISearchEngine::Get().FindRegisteredClass(InSpec.NewClassName, InSpec.NewMajorVersion, RegistryClassInfo))
			{
				return RegistryClassInfo.ToRegistryKey();
			}

			return FNodeClassRegistryKey::GetInvalid();
		}
	} // namespace NodeUpdatePrivate

	FNodeUpdateTransform::FNodeUpdateTransform(TSharedRef<const FNodeUpdateSpec> InSpec,
		const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey)
		: FBaseNodeUpdateTransform(InNewNodeClassKey), Spec(MoveTemp(InSpec))
	{
	}

	Metasound::Frontend::FNodeUpdateTransformData FNodeUpdateTransform::CreateNodeUpdateTransformData(
		const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, const FGuid* InPageID) const
	{
		using namespace Metasound::Frontend;
		using namespace NodeUpdatePrivate;

		FNodeUpdateTransformData Data = FBaseNodeUpdateTransform::CreateNodeUpdateTransformData(InBuilder, InNodeID, InPageID);

		const FNodeClassRegistryKey NewClassKey = GetNewNodeClassKey();

		Data.NodeReplacementData.Configuration = BuildNewNodeConfiguration(NewClassKey);

		RemapConnections(Data.NodeReplacementData.InputConnections, Spec->InputVertexRemap, TEXT("input"), NewClassKey);
		RemapConnections(Data.NodeReplacementData.OutputConnections, Spec->OutputVertexRemap, TEXT("output"), NewClassKey);

		ReportNodeUpdateProblems(NewClassKey, Data.NodeReplacementData, InBuilder, InPageID);

		return Data;
	}

	bool FNodeUpdateTransform::ShouldAutoApply() const
	{
		// A rewrite on load cannot be undone once saved. The transform stays registered for a deliberate Update call.
		return false;
	}

	TInstancedStruct<FMetaSoundFrontendNodeConfiguration> FNodeUpdateTransform::BuildNewNodeConfiguration(
		const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey) const
	{
		using namespace Metasound::Frontend;

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(InNewNodeClassKey);

		if (FMetaSoundDynamicInterfaceNodeConfiguration* DynamicConfiguration = Configuration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>())
		{
			DynamicConfiguration->VariantSelections.Append(Spec->VariantSelections);
			DynamicConfiguration->SubInterfaceCounts.Append(Spec->SubInterfaceCounts);
		}
		else if (!Spec->VariantSelections.IsEmpty() || !Spec->SubInterfaceCounts.IsEmpty())
		{
			UE_LOGF(LogMetaSound, Error,
				"MetaSound node update to '%ls' sets variant or sub-interface configuration, but that class does not use "
				"FMetaSoundDynamicInterfaceNodeConfiguration. The configuration will be ignored.",
				*InNewNodeClassKey.ToString());
		}

		return Configuration;
	}

	void FNodeUpdateTransform::ReportNodeUpdateProblems(
		const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey,
		const Metasound::Frontend::NodeReplacement::FNodeInstanceReplacementData& InReplacementData,
		const FMetaSoundFrontendDocumentBuilder& InBuilder,
		const FGuid* InPageID) const
	{
		using namespace Metasound::Frontend;

		// Only reachable if the replacement was unregistered since startup, where registration proved it resolved.
		FClassInterface ClassInterface;
		if (!ensureMsgf(INodeClassRegistry::GetChecked().FindClassInterface(InNewNodeClassKey, ClassInterface),
			TEXT("MetaSound node update from '%s' has lost its replacement class '%s'."),
			*Spec->OldClassName.ToString(), *InNewNodeClassKey.ToString()))
		{
			return;
		}

		const FString NewClassString = InNewNodeClassKey.ToString();

		// Counts outside the declared range are clamped which drops the extra vertices.
		for (const TPair<FName, uint32>& Count : Spec->SubInterfaceCounts)
		{
			const FSubInterfaceDescription* Description = Algo::FindBy(ClassInterface.GetSubInterfaceDescriptions(), Count.Key,
				[](const FSubInterfaceDescription& InDescription) { return InDescription.SubInterfaceName; });

			if (!Description)
			{
				UE_LOGF(LogMetaSound, Warning, "MetaSound node update to '%ls' sets unknown sub-interface '%ls'.",
					*NewClassString, *Count.Key.ToString());
			}
			else if (Count.Value < Description->Min || Count.Value > Description->Max)
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound node update to '%ls' sets sub-interface '%ls' to %u, outside its range of %u to %u. "
					"The count will be clamped and the surplus vertices dropped.",
					*NewClassString, *Count.Key.ToString(), Count.Value, Description->Min, Description->Max);
			}
		}

		// An unsupported selection leaves the vertex unresolved, and the node falls back to its first declared type.
		for (const TPair<FName, FName>& Selection : Spec->VariantSelections)
		{
			const FVariantDescription* Description = Algo::FindBy(ClassInterface.GetVariantDescriptions(), Selection.Key,
				[](const FVariantDescription& InDescription) { return InDescription.VariantName; });

			if (!Description)
			{
				UE_LOGF(LogMetaSound, Warning, "MetaSound node update to '%ls' sets unknown variant '%ls'.",
					*NewClassString, *Selection.Key.ToString());
			}
			else if (!Description->DataTypes.Contains(Selection.Value))
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound node update to '%ls' sets variant '%ls' to unsupported data type '%ls'. "
					"The vertex will resolve to the first declared type instead.",
					*NewClassString, *Selection.Key.ToString(), *Selection.Value.ToString());
			}
		}

		// A variant the spec never mentions is reported nowhere else. ApplyVariantConfigurations skips it without
		// logging, and the loop above only visits variants the spec does contain.
		for (const FVariantDescription& Description : ClassInterface.GetVariantDescriptions())
		{
			if (!Spec->VariantSelections.Contains(Description.VariantName))
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound node update to '%ls' selects no data type for variant '%ls', so every vertex on that "
					"variant stays untyped and drops its connections and authored defaults.",
					*NewClassString, *Description.VariantName.ToString());
			}
		}

		const FVertexInterface NewVertexInterface = ClassInterface.CreateVertexInterface(Spec->SubInterfaceCounts, Spec->VariantSelections);

		for (const TPair<FName, NodeReplacement::FInputConnectionInfo>& Connection : InReplacementData.InputConnections)
		{
			const FName& VertexName = Connection.Key;
			const NodeReplacement::FInputConnectionInfo& ConnectionInfo = Connection.Value;

			// Nothing authored on this vertex, so nothing for the update to lose.
			const bool bIsConnected = ConnectionInfo.ConnectedOutput.IsSet();
			if (!bIsConnected && !ConnectionInfo.bLiteralSet)
			{
				continue;
			}

			if (!NewVertexInterface.ContainsInputVertex(VertexName))
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound node update to '%ls' has no input vertex '%ls', so %ls will be dropped. "
					"Add an InputVertexRemap entry if the replacement renamed it.",
					*NewClassString, *VertexName.ToString(),
					bIsConnected ? TEXT("a connection") : TEXT("an authored default"));

				continue;
			}

			const FInputDataVertex& NewVertex = NewVertexInterface.GetInputVertex(VertexName);

			if (bIsConnected)
			{
				if (NewVertex.DataTypeName == GVariantDataTypeName)
				{
					UE_LOGF(LogMetaSound, Warning,
						"MetaSound node update to '%ls' leaves input vertex '%ls' untyped, so a connection will be "
						"dropped. Select a data type for the variant that vertex belongs to.",
						*NewClassString, *VertexName.ToString());
				}
				else if (const FMetasoundFrontendVertex* ConnectedOutput = InBuilder.FindNodeOutput(
					ConnectionInfo.ConnectedOutput.NodeID, ConnectionInfo.ConnectedOutput.VertexID, InPageID))
				{
					// Matching the name only gets the edge as far as the builder's castability gate, so a vertex
					// that kept its name across a retype still loses whatever was wired to it.
					if (!Metasound::IsCastable(ConnectedOutput->TypeName, NewVertex.DataTypeName))
					{
						UE_LOGF(LogMetaSound, Warning,
							"MetaSound node update to '%ls' retypes input vertex '%ls' from '%ls' to '%ls', which "
							"cannot accept the connected output's '%ls', so a connection will be dropped.",
							*NewClassString, *VertexName.ToString(), *ConnectionInfo.DataType.ToString(),
							*NewVertex.DataTypeName.ToString(), *ConnectedOutput->TypeName.ToString());
					}
				}
			}

			// A literal is a concrete typed value, so a retyped vertex only carries its authored default over when
			// that default happens to be the new type's preferred literal type. Mirrors the builder's own test.
			if (ConnectionInfo.bLiteralSet && ConnectionInfo.DataType != NewVertex.DataTypeName)
			{
				const ELiteralType PreferredLiteralType = IDataTypeRegistry::Get().GetDesiredLiteralType(NewVertex.DataTypeName);
				if (ConnectionInfo.DefaultValue.GetType() != GetMetasoundFrontendLiteralType(PreferredLiteralType))
				{
					UE_LOGF(LogMetaSound, Warning,
						"MetaSound node update to '%ls' retypes input vertex '%ls' from '%ls' to '%ls', so its "
						"authored default will be dropped and the replacement's own default used instead.",
						*NewClassString, *VertexName.ToString(), *ConnectionInfo.DataType.ToString(),
						*NewVertex.DataTypeName.ToString());
				}
			}
		}

		for (const TPair<FName, NodeReplacement::FOutputConnectionInfo>& Connection : InReplacementData.OutputConnections)
		{
			const FName& VertexName = Connection.Key;
			const NodeReplacement::FOutputConnectionInfo& ConnectionInfo = Connection.Value;

			const bool bIsConnected = Algo::AnyOf(ConnectionInfo.ConnectedInputs,
				[](const FMetasoundFrontendVertexHandle& InHandle) { return InHandle.IsSet(); });

			if (!bIsConnected)
			{
				continue;
			}

			if (!NewVertexInterface.ContainsOutputVertex(VertexName))
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound node update to '%ls' has no output vertex '%ls', so a connection will be dropped. "
					"Add an OutputVertexRemap entry if the replacement renamed it.",
					*NewClassString, *VertexName.ToString());

				continue;
			}

			const FOutputDataVertex& NewVertex = NewVertexInterface.GetOutputVertex(VertexName);

			if (NewVertex.DataTypeName == GVariantDataTypeName)
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound node update to '%ls' leaves output vertex '%ls' untyped, so its connections will be "
					"dropped. Select a data type for the variant that vertex belongs to.",
					*NewClassString, *VertexName.ToString());

				continue;
			}

			for (const FMetasoundFrontendVertexHandle& ConnectedInputHandle : ConnectionInfo.ConnectedInputs)
			{
				if (!ConnectedInputHandle.IsSet())
				{
					continue;
				}

				const FMetasoundFrontendVertex* ConnectedInput = InBuilder.FindNodeInput(
					ConnectedInputHandle.NodeID, ConnectedInputHandle.VertexID, InPageID);

				if (ConnectedInput && !Metasound::IsCastable(NewVertex.DataTypeName, ConnectedInput->TypeName))
				{
					UE_LOGF(LogMetaSound, Warning,
						"MetaSound node update to '%ls' retypes output vertex '%ls' from '%ls' to '%ls', which the "
						"connected input's '%ls' cannot accept, so a connection will be dropped.",
						*NewClassString, *VertexName.ToString(), *ConnectionInfo.DataType.ToString(),
						*NewVertex.DataTypeName.ToString(), *ConnectedInput->TypeName.ToString());
				}
			}
		}
	}

	TArray<FNodeUpdateRegistration> RegisterNodeUpdates(TConstArrayView<FNodeUpdateSpec> InSpecs)
	{
		using namespace Metasound::Frontend;
		using namespace NodeUpdatePrivate;

		INodeClassRegistry& NodeClassRegistry = INodeClassRegistry::GetChecked();

		TArray<FNodeUpdateRegistration> Registrations;
		Registrations.Reserve(InSpecs.Num());

		for (const FNodeUpdateSpec& Spec : InSpecs)
		{
			const FNodeClassRegistryKey NewNodeClassKey = ResolveNewNodeClassKey(Spec);
			if (!NewNodeClassKey.IsValid())
			{
				UE_LOGF(LogMetaSound, Error,
					"Skipping MetaSound node update from '%ls' v%d: replacement class '%ls' v%d is not registered. "
					"Node updates register from StartupModule, after the nodes themselves.",
					*Spec.OldClassName.ToString(), Spec.OldMajorVersion, *Spec.NewClassName.ToString(), Spec.NewMajorVersion);

				continue;
			}

			if (NodeClassRegistry.FindCustomNodeUpdateTransform(Spec.OldClassName, Spec.OldMajorVersion).IsValid())
			{
				UE_LOGF(LogMetaSound, Error,
					"Skipping MetaSound node update from '%ls' v%d: that class and major version already has an "
					"update transform registered.",
					*Spec.OldClassName.ToString(), Spec.OldMajorVersion);

				continue;
			}

			// Mirrors IsCustomNodeUpdateTransformWellFormed. RegisterCustomNodeUpdateTransform returns void and
			// drops a rejected registration behind an ensureMsgf, so without this the rejection passes unnoticed.
			const bool bTargetsDifferentClass = Spec.OldClassName != NewNodeClassKey.ClassName;
			const bool bTargetsNextMajorVersion = NewNodeClassKey.Version.Major == (Spec.OldMajorVersion + 1);
			if (!bTargetsDifferentClass && !bTargetsNextMajorVersion)
			{
				UE_LOGF(LogMetaSound, Error,
					"Skipping MetaSound node update from '%ls' v%d to '%ls' v%d: an update keeping the same class "
					"name must target the next major version.",
					*Spec.OldClassName.ToString(), Spec.OldMajorVersion, *NewNodeClassKey.ClassName.ToString(),
					NewNodeClassKey.Version.Major);

				continue;
			}

			const TSharedRef<const FBaseNodeUpdateTransform> Transform =
				MakeShared<FNodeUpdateTransform>(MakeShared<FNodeUpdateSpec>(Spec), NewNodeClassKey);

			NodeClassRegistry.RegisterCustomNodeUpdateTransform(Spec.OldClassName, Spec.OldMajorVersion, Transform);

			// RegisterCustomNodeUpdateTransform returns void and drops a rejected registration behind an
			// ensureMsgf, so read the key back rather than assume the checks above caught everything. Claiming a
			// key this call did not actually fill would hand UnregisterNodeUpdates someone else's transform.
			if (NodeClassRegistry.FindCustomNodeUpdateTransform(Spec.OldClassName, Spec.OldMajorVersion).Get() != &Transform.Get())
			{
				continue;
			}

			Registrations.Add(FNodeUpdateRegistration{ Spec.OldClassName, Spec.OldMajorVersion });
		}

		return Registrations;
	}

	void UnregisterNodeUpdates(TConstArrayView<FNodeUpdateRegistration> InRegistrations)
	{
		using namespace Metasound::Frontend;

		INodeClassRegistry& NodeClassRegistry = INodeClassRegistry::GetChecked();

		for (const FNodeUpdateRegistration& Registration : InRegistrations)
		{
			NodeClassRegistry.UnregisterCustomNodeUpdateTransform(Registration.OldClassName, Registration.OldMajorVersion);
		}
	}

	TMap<FName, FName> MakeIndexedVertexRemap(
		const TCHAR* InOldNameFormat, const TCHAR* InNewBaseName, int32 InCount)
	{
		TMap<FName, FName> Remap;
		Remap.Reserve(InCount);

		const FName NewBaseName(InNewBaseName);
		checkf(NewBaseName.GetNumber() == NAME_NO_NUMBER_INTERNAL,
			TEXT("Sub-interface vertex base name '%s' cannot carry a trailing number."), InNewBaseName);

		for (int32 Index = 0; Index < InCount; ++Index)
		{
			const FName OldName = *FString::Format(InOldNameFormat, { Index });

			// The declaration is itself instance 0, so only 1..N-1 get inserted and renamed. Their FName
			// number is index plus one and rendering subtracts one, so they read as _1.._N-1. There is no _0.
			FName NewName = NewBaseName;

			if (Index > 0)
			{
				NewName.SetNumber(Index + 1);
			}

			Remap.Add(OldName, NewName);
		}

		return Remap;
	}

	TArray<FNodeUpdateSpec> MakeVariantNodeUpdateSpecs(
		const FMetasoundFrontendClassName& InNewClassName,
		int32 InNewMajorVersion,
		TConstArrayView<FVariantNodeUpdateEntry> InEntries)
	{
		TArray<FNodeUpdateSpec> Specs;
		Specs.Reserve(InEntries.Num());

		for (const FVariantNodeUpdateEntry& Entry : InEntries)
		{
			FNodeUpdateSpec& Spec = Specs.AddDefaulted_GetRef();
			Spec.OldClassName = Entry.OldClassName;
			Spec.OldMajorVersion = Entry.OldMajorVersion;
			Spec.NewClassName = InNewClassName;
			Spec.NewMajorVersion = InNewMajorVersion;
			Spec.VariantSelections = Entry.VariantSelections;
		}

		return Specs;
	}
} // namespace Metasound::Experimental::DynamicInterface

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_EDITOR
