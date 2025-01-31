// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/ContainersFwd.h"
#include "Memory/MemoryFwd.h"

namespace PlainProps
{

class FReadBatchId;
struct FStructView;

[[nodiscard]] FReadBatchId ParseBatch(TArray64<uint8>& OutData, TArray<FStructView>& OutObjects, FUtf8StringView YamlView);

} // namespace PlainProps
