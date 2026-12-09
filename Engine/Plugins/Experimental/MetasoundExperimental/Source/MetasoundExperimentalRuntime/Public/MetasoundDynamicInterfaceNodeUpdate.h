// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "MetasoundConfigurableNodeUpdate.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

// Node updates onto replacements configured by FMetaSoundDynamicInterfaceNodeConfiguration. Builds on
// MetasoundConfigurableNodeUpdate.h.
//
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
	struct FNodeUpdateSpec : public NodeUpdate::FNodeUpdateSpec
	{
		// Applied before ConfigureReplacement.
		TMap<FName, FName> VariantSelections;   // Variant name -> data type name
		TMap<FName, uint32> SubInterfaceCounts; // Sub-interface name -> instance count
	};

	// Applies the spec's variant selections and sub-interface counts.
	class FNodeUpdateTransform : public NodeUpdate::FNodeUpdateTransform
	{
	public:
		METASOUNDEXPERIMENTALRUNTIME_API FNodeUpdateTransform(
			TSharedRef<const FNodeUpdateSpec> InSpec,
			const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey);

		const FNodeUpdateSpec& GetSpec() const
		{
			return Spec.Get();
		}

	protected:
		METASOUNDEXPERIMENTALRUNTIME_API virtual void ConfigureReplacement(
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration) const override;

		METASOUNDEXPERIMENTALRUNTIME_API virtual void GetReplacementVertexTypes(
			const TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InConfiguration,
			TMap<FName, FName>& OutInputTypes,
			TMap<FName, FName>& OutOutputTypes) const override;

		METASOUNDEXPERIMENTALRUNTIME_API virtual void ReportConfigurationProblems() const override;

	private:
		TSharedRef<const FNodeUpdateSpec> Spec;
	};

	using NodeUpdate::FNodeUpdateRegistration;
	using NodeUpdate::UnregisterNodeUpdates;

	// Registers one transform per spec and returns those that registered.
	METASOUNDEXPERIMENTALRUNTIME_API TArray<FNodeUpdateRegistration> RegisterNodeUpdates(TConstArrayView<FNodeUpdateSpec> InSpecs);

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
