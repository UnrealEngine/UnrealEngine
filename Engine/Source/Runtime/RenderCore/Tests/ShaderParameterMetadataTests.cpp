// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Containers/UnrealString.h"
#include "Math/Vector4.h"
#include "Memory/SharedBuffer.h"
#include "ShaderBuildSchema.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterMetadata.h"
#include "ShaderParameterMetadataBuilder.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "TestHarness.h"

#if WITH_EDITORONLY_DATA

// Only a uniform buffer struct in the global list is registered by layout hash, because only those are removed from the
// registry when destroyed. The structs that a shader build reads from its parameter structures are not in the list.
TEST_CASE("Shaders::RenderCore::StandaloneUniformBufferStructIsNotRegistered", "[RenderCore]")
{
	using namespace UE::ShaderBuild;

	FShaderParametersMetadataBuilder UniformBufferBuilder;
	UniformBufferBuilder.AddParam<FVector4f>(TEXT("Color"));
	UniformBufferBuilder.AddParam<float>(TEXT("Scale"));
	const TUniquePtr<FShaderParametersMetadata> UniformBuffer(UniformBufferBuilder.Build(
		FShaderParametersMetadata::EUseCase::UniformBuffer,
		EUniformBufferBindingFlags::Shader,
		/* InLayoutName = */ TEXT("FStandaloneTestUniformBuffer"),
		/* InStructTypeName = */ TEXT("FStandaloneTestUniformBuffer"),
		/* InShaderVariableName = */ TEXT("StandaloneTestUniformBuffer"),
		/* InStaticSlotName = */ nullptr,
		__FILE__,
		__LINE__,
		/* bForceCompleteInitialization = */ true));
	CHECK(FindUniformBufferStructByLayoutHash(UniformBuffer->GetLayout().GetHash()) != UniformBuffer.Get());

	// A build receives a uniform buffer struct as a reference from the root parameter structure of its shader.
	FShaderParametersMetadataBuilder RootBuilder;
	RootBuilder.AddParam<float>(TEXT("Exposure"));
	RootBuilder.AddReferencedStruct(TEXT("Referenced"), UniformBuffer.Get());
	const TUniquePtr<FShaderParametersMetadata> Root(
		RootBuilder.Build(FShaderParametersMetadata::EUseCase::ShaderParameterStruct, TEXT("FStandaloneTestRoot")));

	const FSharedBuffer Blob = WriteParameterStructures(*Root);
	FString Error;
	TSharedPtr<const FParameterStructures> Read = FParameterStructures::Read(Blob.GetView(), Error);
	REQUIRE(Read);
	const FShaderParametersMetadata* ReadRoot = Read->GetRoot();
	REQUIRE(ReadRoot);
	REQUIRE(ReadRoot->GetMembers().Num() == 2);

	const FShaderParametersMetadata* ReadUniformBuffer = ReadRoot->GetMembers()[1].GetStructMetadata();
	REQUIRE(ReadUniformBuffer);
	REQUIRE(ReadUniformBuffer != UniformBuffer.Get());
	REQUIRE(ReadUniformBuffer->GetUseCase() == FShaderParametersMetadata::EUseCase::UniformBuffer);

	const uint32 ReadLayoutHash = ReadUniformBuffer->GetLayout().GetHash();
	CHECK(FindUniformBufferStructByLayoutHash(ReadLayoutHash) != ReadUniformBuffer);

	// A struct that was registered and then destroyed would remain in the registry.
	Read.Reset();
	CHECK(FindUniformBufferStructByLayoutHash(ReadLayoutHash) != ReadUniformBuffer);
}

#endif // WITH_EDITORONLY_DATA

#endif // WITH_LOW_LEVEL_TESTS
