// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tag.h"

#include "Simulation.Tags.read_tags.gen.h"
#include "Simulation.Tags.read_tags_proxy.gen.h"

namespace verse
{

// Read-only object over a tags owner. The owner is reachable only through ProxySource, which is internal on the Verse side, so no cast recovers it.
class read_tags_proxy : public UObject
{
	READ_TAGS_PROXY_DEF()

public:
	TVal<TInterfaceInstance<verse::read_tags>> ProxySource{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
};

} // namespace verse
