// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"

#include "MetasoundDynamicInterfaceNodeConfiguration.generated.h"

#define UE_API METASOUNDFRONTEND_API

/**
 * Built-in FMetaSoundFrontendNodeConfiguration subclass that stores
 * sub-interface instance counts and variant type selections as serializable
 * UPROPERTY data. Node developers who declare a FClassInterface with
 * sub-interfaces and/or variants can use this configuration type (or have
 * it auto-applied) instead of writing a custom configuration subclass.
 *
 * Sub-interface counts are stored as a map of sub-interface name to instance
 * count. Variant selections are stored as a map of variant name to data type
 * name.
 *
 * OverrideDefaultInterface() looks up the FClassInterface from the node
 * registry and calls CreateVertexInterface() with the stored configurations,
 * producing a FMetasoundFrontendClassInterface with the correct vertex layout.
 * 
 * GetSettableVertexDataTypes, CanSetVertexDataType and TrySetVertexDataType
 * provide an API for changing the data type of a vertex when it is possible. 
 */
USTRUCT()
struct FMetaSoundDynamicInterfaceNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	/** Sub-interface instance counts, keyed by sub-interface name. */
	UPROPERTY()
	TMap<FName, uint32> SubInterfaceCounts;

	/** Variant type selections, keyed by variant name. */
	UPROPERTY()
	TMap<FName, FName> VariantSelections;

	UE_API virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	UE_API virtual void InitializeDefaults(const FMetasoundFrontendClass& InNodeClass) override;

	UE_EXPERIMENTAL_OVERRIDE(5.6, "Node operator data is still under development")
	UE_API virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;

	/** Returns the instance count of the sub-interface after the default and the min/max clamp. 0 if the class has no such sub-interface. */
	UE_EXPERIMENTAL(6.0, "Node configuration sub-interface API is still under development")
	UE_API uint32 GetSubInterfaceCount(const FMetasoundFrontendClass& InClass, FName InSubInterfaceName) const;

	/** Returns true if the class has the sub-interface and InCount is within its min and max. Mutates nothing. */
	UE_EXPERIMENTAL(6.0, "Node configuration sub-interface API is still under development")
	UE_API bool CanSetSubInterfaceCount(const FMetasoundFrontendClass& InClass, FName InSubInterfaceName, uint32 InCount) const;

	/** Sets the instance count if CanSetSubInterfaceCount allows it. Returns false if it changes nothing. */
	UE_EXPERIMENTAL(6.0, "Node configuration sub-interface API is still under development")
	UE_API bool TrySetSubInterfaceCount(const FMetasoundFrontendClass& InClass, FName InSubInterfaceName, uint32 InCount);

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	/** Listed with the variant's data types for a variant vertex, and unset allowed. The answer is the same for every node of the
	 * class, so it covers every sub-interface instance the maximum allows. Fixed for every other vertex and for a variant with no
	 * data types. Only a vertex inside the stored instance counts can be set. */
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	UE_API virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;

protected:
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	UE_API virtual bool ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
		FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	UE_API virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection,
		const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override;

public:
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
	/** A bounded set of configurations covering the class interface's variant types and
	 * sub-interface instance-count boundaries. */
	UE_API virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};

#undef UE_API
