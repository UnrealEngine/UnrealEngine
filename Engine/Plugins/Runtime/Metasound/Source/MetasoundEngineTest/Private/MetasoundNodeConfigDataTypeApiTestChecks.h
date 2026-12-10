// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"

// Checks every implementer of the node configuration data type API must pass. Each check returns one description per mismatch.
// An empty array means the check passed.

namespace Metasound::Test::NodeConfigDataTypeApiChecks
{
	/** The class interface a node of InClass presents with InConfiguration. It is the configuration's override, or the class's
	 * default interface if the configuration has none. */
	FMetasoundFrontendClassInterface CreateClassInterface(const FMetaSoundFrontendNodeConfiguration& InConfiguration,
		const FMetasoundFrontendClass& InClass);

	/** A node of InClass that presents InInterface. */
	FMetasoundFrontendNode MakeNodePresenting(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendClassInterface& InInterface);

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	/** What one set through the data type API reported and returned. */
	struct FSetResult
	{
		bool bCanSet = false;

		// What TrySetVertexDataType returned.
		bool bTrySet = false;

		// The change list CanSetVertexDataType reported.
		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;

		// The class interface after the set, invalid if the set was refused.
		TInstancedStruct<FMetasoundFrontendClassInterface> ClassInterface;
	};
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	/** Asks CanSetVertexDataType for the change list, then calls TrySetVertexDataType. A successful set mutates
	 * InOutConfiguration. InBefore is the class interface the node presents before the set. */
	FSetResult SetVertexDataType(FMetaSoundFrontendNodeConfiguration& InOutConfiguration, const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendClassInterface& InBefore, FName InVertexName, EVertexDirection InDirection, FName InDataType);

	/** CanSetVertexDataType and TrySetVertexDataType agree: a set that CanSetVertexDataType allows succeeds, and a set it refuses
	 * fails. */
	TArray<FString> FindSetAgreementMismatches(const FSetResult& InSet);

	/** The change list names exactly the vertices the returned interface retypes, adds, and removes against InBefore. Each
	 * entry carries the vertex's data type and access type after the change, or before it for a removed vertex. The difference comes
	 * from a dry run of FMetasoundFrontendNodeInterface::Update on InBefore, the debug check the builder runs under DO_CHECK.
	 * The set must change the requested vertex's data type. A configuration may report an unchanged vertex as Retyped, and no update
	 * shows it. If the data type stays the same, the check reports a mismatch. */
	TArray<FString> FindChangeListMismatches(const FMetasoundFrontendClassInterface& InBefore, FName InVertexName, EVertexDirection InDirection,
		const FSetResult& InSet);

	/** For an External class, the returned interface matches InExpected, the interface of a configuration put in the set's target
	 * state directly. The check compares each vertex and each input default. A class of any other class type passes. */
	TArray<FString> FindDerivedInterfaceMismatches(const FMetasoundFrontendClassInterface& InExpected,
		const FMetasoundFrontendClass& InClass, const FSetResult& InSet);

	/** One line per mismatch, for a test's failure message. */
	FString DescribeMismatches(const TArray<FString>& InMismatches);
} // namespace Metasound::Test::NodeConfigDataTypeApiChecks

#endif // WITH_DEV_AUTOMATION_TESTS
