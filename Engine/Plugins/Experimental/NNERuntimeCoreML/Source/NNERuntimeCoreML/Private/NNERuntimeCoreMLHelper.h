// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
