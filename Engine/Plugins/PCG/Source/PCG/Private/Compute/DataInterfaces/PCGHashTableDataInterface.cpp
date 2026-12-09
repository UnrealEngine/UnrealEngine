// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/DataInterfaces/PCGHashTableDataInterface.h"

#include "Compute/PCGComputeCommon.h"

#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGHashTableDataInterface)

namespace PCGHashTableDataInterface
{
	static TCHAR const* TemplateFilePath = TEXT("/Plugin/PCG/Private/PCGHashTableDataInterface.ush");

#if WITH_EDITOR
	static void AddFindFunction(TArray<FShaderFunctionDefinition>& OutFunctions, const FString& InName)
	{
		OutFunctions.AddDefaulted_GetRef()
			.SetName(InName)
			.AddParam(EShaderFundamentalType::Uint) // InKey
			.AddParam(EShaderFundamentalType::Uint) // InInitialIndex
			.AddReturnType(EShaderFundamentalType::Int); // Slot, or -1 if absent
	}
#endif // WITH_EDITOR
}

void UPCGHashTableDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	Super::GetSupportedInputs(OutFunctions);

#if WITH_EDITOR
	PCGHashTableDataInterface::AddFindFunction(OutFunctions, PCGComputeHelpers::GetSRVFunction(TEXT("HashTableFind")));
#endif
}

void UPCGHashTableDataInterface::GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	Super::GetSupportedOutputs(OutFunctions);

#if WITH_EDITOR
	PCGHashTableDataInterface::AddFindFunction(OutFunctions, PCGComputeHelpers::GetUAVFunction(TEXT("HashTableFind")));

	OutFunctions.AddDefaulted_GetRef()
		.SetName(PCGComputeHelpers::GetUAVFunction(TEXT("HashTableAdd")))
		.AddParam(EShaderFundamentalType::Uint) // InKey
		.AddParam(EShaderFundamentalType::Uint) // InInitialIndex
		.AddParam(EShaderFundamentalType::Uint, 0, 0, EShaderParamModifier::Out) // OutSlot (0xFFFFFFFF if the table is full)
		.AddReturnType(EShaderFundamentalType::Bool); // True if the key was inserted for the first time
#endif
}

TCHAR const* UPCGHashTableDataInterface::GetShaderVirtualPath() const
{
	return PCGHashTableDataInterface::TemplateFilePath;
}

void UPCGHashTableDataInterface::GetShaderHash(FString& InOutKey) const
{
	Super::GetShaderHash(InOutKey);
	GetShaderFileHashPlatformInvariant(PCGHashTableDataInterface::TemplateFilePath).AppendString(InOutKey);
}

void UPCGHashTableDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
#if WITH_EDITOR
	// Raw buffer template first: it declares the buffer resources and GetNumElements that the hash table functions build on.
	Super::GetHLSL(OutHLSL, InDataInterfaceName);

	FString TemplateFile;
	if (!ensure(LoadShaderSourceFile(PCGHashTableDataInterface::TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr)))
	{
		return;
	}

	const FString ExpandedTemplate = PCGComputeHelpers::ExpandShaderTemplateForSRVUAV(TemplateFile);

	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};
	OutHLSL += FString::Format(*ExpandedTemplate, TemplateArgs);
#endif // WITH_EDITOR
}
