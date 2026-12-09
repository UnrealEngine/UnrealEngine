// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/DataInterfaces/PCGRawBufferDataInterface.h"

#include "PCGHashTableDataInterface.generated.h"

/**
 * A raw buffer used as a linear-probe hash table: every uint element is a slot holding (key + 1), 0 = empty.
 * Adds HashTableAdd/HashTableFind accessors on top of the raw buffer functions. Callers supply the key and the
 * initial probe index (typically two independent hashes of the same source data). Buffer size is the slot count,
 * and the buffer must be zero-initialized.
 */
UCLASS(ClassGroup = (Procedural))
class UPCGHashTableDataInterface : public UPCGRawBufferDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGHashTable"); }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	TCHAR const* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	//~ End UComputeDataInterface Interface
};
