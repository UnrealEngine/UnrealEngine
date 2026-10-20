// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeUpdateTransform.h"
#include "MetasoundFrontendRegistryKey.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

struct FMetaSoundFrontendDocumentBuilder;

// Carries nodes that shipped as one registration per data type or per sub-interface count onto a single
// replacement configured by FMetaSoundDynamicInterfaceNodeConfiguration. The updates never auto-apply.
//
// Authoring a node update takes two places. Beside the replacement node, a spec getter and one RegisterNodeUpdates
// call in FMetasoundExperimentalRuntimeModule::StartupModule, declared in MetasoundExperimentalNodeUpdates.h.
// Registration lives in the module rather than beside the node because RegisterNodeUpdates resolves each
// replacement's registered minor version from the registry before it constructs the transform, so the replacement
// has to be registered first.
// Abs shipped as four registrations, {"AbsoluteValue", "Abs", <data type>} at v1, which collapse onto one configurable
// {"UE", "Abs", ""}:
//
//   namespace Metasound::Experimental::ConfigurableAbsNode
//   {
//       const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
//       {
//           static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
//               /*NewClassName*/ FMetasoundFrontendClassName{ "UE", "Abs", "" }, /*NewMajorVersion*/ 1,
//               {
//                   // Old class as registered,           major, variant selections for the replacement
//                   { { "AbsoluteValue", "Abs", "Int32" }, 1,     { { "DataType", "Int32" } } },
//                   { { "AbsoluteValue", "Abs", "Float" }, 1,     { { "DataType", "Float" } } },
//               });
//
//           return Specs;
//       }
//   }

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Experimental::DynamicInterface
{
	// Maps one old registered node class onto a configurable replacement.
	// Update transforms are keyed on (class name, major version), so collapsing N registrations takes N specs.
	struct FNodeUpdateSpec
	{
		// Some node families put their variance in the Name, not the Variant.
		FMetasoundFrontendClassName OldClassName;
		int32 OldMajorVersion = 1;

		// Minor version is resolved from the registry, not set here.
		FMetasoundFrontendClassName NewClassName;
		int32 NewMajorVersion = 1;

		TMap<FName, FName> VariantSelections;   // Variant name -> data type name
		TMap<FName, uint32> SubInterfaceCounts; // Sub-interface name -> instance count

		// Old vertex name -> new, absent means unchanged. Connections restore by name, so a rename
		// without an entry loses its edge.
		TMap<FName, FName> InputVertexRemap;
		TMap<FName, FName> OutputVertexRemap;
	};

	// Applies one update spec. The builder sets node configuration before restoring connections, so the
	// replacement's pins are in their configured layout by the time the remap is matched up. The replacement class
	// has to be registered by the time an update is applied, since Update adds it by exact major and minor.
	class FNodeUpdateTransform : public Metasound::Frontend::FBaseNodeUpdateTransform
	{
	public:
		METASOUNDEXPERIMENTALRUNTIME_API FNodeUpdateTransform(
			TSharedRef<const FNodeUpdateSpec> InSpec,
			const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey);

		// Reaches the spec through the registered transform, so what an update renamed is recorded in one
		// place rather than in a lookup table kept alongside the registry.
		const FNodeUpdateSpec& GetSpec() const
		{
			return Spec.Get();
		}

		METASOUNDEXPERIMENTALRUNTIME_API virtual Metasound::Frontend::FNodeUpdateTransformData CreateNodeUpdateTransformData(
			const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, const FGuid* InPageID) const override;

		// Never auto-applied, so autoupdate leaves a loaded asset on its old classes.
		METASOUNDEXPERIMENTALRUNTIME_API virtual bool ShouldAutoApply() const override;

	private:
		// Typed to match the replacement's registration, otherwise the builder discards it.
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> BuildNewNodeConfiguration(
			const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey) const;

		// Logs what the update drops and what the spec got wrong, before anything is rewritten. Takes the
		// builder to type-check the vertices on the far end of each connection.
		void ReportNodeUpdateProblems(
			const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey,
			const Metasound::Frontend::NodeReplacement::FNodeInstanceReplacementData& InReplacementData,
			const FMetaSoundFrontendDocumentBuilder& InBuilder,
			const FGuid* InPageID) const;

		TSharedRef<const FNodeUpdateSpec> Spec;
	};

	// One transform this module put in the registry, returned by RegisterNodeUpdates so teardown can remove
	// exactly what it registered.
	struct FNodeUpdateRegistration
	{
		FMetasoundFrontendClassName OldClassName;
		int32 OldMajorVersion = 1;
	};

	// Registers one transform per spec, skipping and logging any it cannot, and returns the ones that took. Call
	// from StartupModule after METASOUND_REGISTER_ITEMS_IN_MODULE. Pass the result to UnregisterNodeUpdates,
	// since registry keys carry no owner and unregistering from the specs could delete another module's transform.
	METASOUNDEXPERIMENTALRUNTIME_API TArray<FNodeUpdateRegistration> RegisterNodeUpdates(TConstArrayView<FNodeUpdateSpec> InSpecs);

	METASOUNDEXPERIMENTALRUNTIME_API void UnregisterNodeUpdates(TConstArrayView<FNodeUpdateRegistration> InRegistrations);

	// Maps indexed names like "In 0".."In 7" onto sub-interface instance naming, where instance 0 keeps the bare
	// prototype name and the rest get _1.._N-1. There is no Base_0.
	// InOldNameFormat takes the index as {0}, InNewBaseName is the replacement's prototype vertex name.
	// MakeIndexedVertexRemap(TEXT("In {0}"), TEXT("In"), 5) gives { "In 0" -> "In", "In 1" -> "In_1", ... "In 4" -> "In_4" }.
	// A node with two counted families per index calls this once per family and Appends the results.
	METASOUNDEXPERIMENTALRUNTIME_API TMap<FName, FName> MakeIndexedVertexRemap(
		const TCHAR* InOldNameFormat, const TCHAR* InNewBaseName, int32 InCount);

	struct FVariantNodeUpdateEntry
	{
		FMetasoundFrontendClassName OldClassName;
		int32 OldMajorVersion = 1;
		TMap<FName, FName> VariantSelections;
	};

	// Takes whole class names and selection maps, so it also covers families with two types in one variant,
	// or the type in the class Name.
	METASOUNDEXPERIMENTALRUNTIME_API TArray<FNodeUpdateSpec> MakeVariantNodeUpdateSpecs(
		const FMetasoundFrontendClassName& InNewClassName,
		int32 InNewMajorVersion,
		TConstArrayView<FVariantNodeUpdateEntry> InEntries);
} // namespace Metasound::Experimental::DynamicInterface

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_EDITOR
