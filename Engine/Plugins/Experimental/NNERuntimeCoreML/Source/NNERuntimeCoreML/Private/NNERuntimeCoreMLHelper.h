// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Misc/Guid.h"

namespace UE::NNERuntimeCoreML::Private
{
enum class EModelType : uint8;
bool IsNPUAvailable();

bool CompileModel(
	TConstArrayView64<uint8> FileData,
	const FGuid& FileId,
	EModelType ModelType,
	bool bCached,
	FString& OutCompiledModelPath,
	FString& OutError
);

} // namespace UE::NNERuntimeCoreML::Private
