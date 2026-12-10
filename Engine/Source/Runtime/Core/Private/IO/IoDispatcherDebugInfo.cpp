// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

namespace UE::IoDispatcherDebug
{

const FName IIoDispatcherDebugInfoProvider::FeatureName("IoDispatcherDebugInfoProvider");

void FMountInfoBuilder::AddFile(FMountFileRecord Record)
{
	MountInfo.Files.Add(MoveTemp(Record));
}

void FMountInfoBuilder::AddProperty(FString Key, FString Value)
{
	MountInfo.Properties.Emplace(MoveTemp(Key), MoveTemp(Value));
}

} // namespace UE::IoDispatcherDebug

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
