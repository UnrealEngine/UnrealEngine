// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WriteTags.h"

#include "VerseTags.Tags.gen.h"

#include "Simulation.Tags.write_tags.gen.ipp"
#include "Simulation.Tags.write_tags_proxy.gen.ipp"

namespace verse { WRITE_TAGS_PROXY_IMPL() }

TInterfaceInstance<verse::write_tags> verse::Tags::AsWriteOnly(TInterfaceInstance<verse::write_tags> TaggedObject)
{
	// An existing write-only object already hides its owner, wrapping it again would only add a hop.
	if (TaggedObject.GetObject()->IsA(verse::write_tags_proxy::StaticClass()))
	{
		return TaggedObject;
	}

	TNonNullPtr<verse::write_tags_proxy> Proxy(NewObject<verse::write_tags_proxy>(verse::GetInstantiationOuter(), NAME_None, verse::GetInstantiationFlags()));
	Proxy->ProxySource.Init(TaggedObject, Proxy);
	return TInterfaceInstance<verse::write_tags>(TNonNullPtr<UObject>(Proxy.Get()));
}
