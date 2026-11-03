// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tag.h"
#include "TagKey.h"

#include "Simulation.Tags.write_tags.gen.h"
#include "Simulation.Tags.write_tags_proxy.gen.h"

namespace verse
{

// Write-only object over a tags owner. The owner is reachable only through ProxySource, which is internal on the Verse side, so no cast recovers it.
class write_tags_proxy : public UObject
{
	WRITE_TAGS_PROXY_DEF()

public:
	TVal<TInterfaceInstance<verse::write_tags>> ProxySource{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
};

} // namespace verse
