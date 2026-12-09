// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundDynamicInterfaceNodeUpdate.h"

#if WITH_EDITOR

#include "Algo/Find.h"
#include "Containers/UnrealString.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundLog.h"
#include "MetasoundVertex.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Experimental::DynamicInterface
{
	FNodeUpdateTransform::FNodeUpdateTransform(TSharedRef<const FNodeUpdateSpec> InSpec,
		const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey)
		: NodeUpdate::FNodeUpdateTransform(InSpec, InNewNodeClassKey), Spec(MoveTemp(InSpec))
	{
	}

	void FNodeUpdateTransform::ConfigureReplacement(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration) const
	{
		if (FMetaSoundDynamicInterfaceNodeConfiguration* DynamicConfiguration = InOutConfiguration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>())
		{
			DynamicConfiguration->VariantSelections.Append(Spec->VariantSelections);
			DynamicConfiguration->SubInterfaceCounts.Append(Spec->SubInterfaceCounts);
		}
		else if (!Spec->VariantSelections.IsEmpty() || !Spec->SubInterfaceCounts.IsEmpty())
		{
			UE_LOGF(LogMetaSound, Error,
				"MetaSound node update to '%ls' sets variant or sub-interface configuration, but that class does not use "
				"FMetaSoundDynamicInterfaceNodeConfiguration. The configuration will be ignored.",
				*GetNewNodeClassKey().ToString());
		}

		NodeUpdate::FNodeUpdateTransform::ConfigureReplacement(InOutConfiguration);
	}

	void FNodeUpdateTransform::GetReplacementVertexTypes(const TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InConfiguration,
		TMap<FName, FName>& OutInputTypes, TMap<FName, FName>& OutOutputTypes) const
	{
		using namespace Metasound::Frontend;

		FClassInterface ClassInterface;
		if (!InConfiguration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>()
			|| !INodeClassRegistry::GetChecked().FindClassInterface(GetNewNodeClassKey(), ClassInterface))
		{
			NodeUpdate::FNodeUpdateTransform::GetReplacementVertexTypes(InConfiguration, OutInputTypes, OutOutputTypes);
			return;
		}

		const FVertexInterface NewVertexInterface = ClassInterface.CreateVertexInterface(Spec->SubInterfaceCounts, Spec->VariantSelections);
		for (const FInputDataVertex& Vertex : NewVertexInterface.GetInputInterface())
		{
			OutInputTypes.Add(Vertex.VertexName, Vertex.DataTypeName);
		}

		for (const FOutputDataVertex& Vertex : NewVertexInterface.GetOutputInterface())
		{
			OutOutputTypes.Add(Vertex.VertexName, Vertex.DataTypeName);
		}
	}

	void FNodeUpdateTransform::ReportConfigurationProblems() const
	{
		using namespace Metasound::Frontend;

		FClassInterface ClassInterface;
		if (!INodeClassRegistry::GetChecked().FindClassInterface(GetNewNodeClassKey(), ClassInterface))
		{
			return;
		}

		const FString NewClassString = GetNewNodeClassKey().ToString();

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

		// An unsupported selection leaves the vertex unset, which fails the update unless the spec allows unset vertices.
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
					"The vertex stays unset, which fails the update unless the spec allows unset vertices.",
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
	}

	TArray<FNodeUpdateRegistration> RegisterNodeUpdates(TConstArrayView<FNodeUpdateSpec> InSpecs)
	{
		TArray<FNodeUpdateRegistration> Registrations;
		Registrations.Reserve(InSpecs.Num());

		for (const FNodeUpdateSpec& Spec : InSpecs)
		{
			const TOptional<FNodeUpdateRegistration> Registration = NodeUpdate::RegisterNodeUpdate(Spec,
				[&Spec](const Metasound::Frontend::FNodeClassRegistryKey& InNewNodeClassKey)
				{
					return MakeShared<FNodeUpdateTransform>(MakeShared<FNodeUpdateSpec>(Spec), InNewNodeClassKey);
				});

			if (Registration.IsSet())
			{
				Registrations.Add(*Registration);
			}
		}

		return Registrations;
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
