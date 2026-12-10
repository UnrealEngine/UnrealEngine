// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReadTags.h"

#include "VerseTags.Tags.gen.h"

#include "Simulation.Tags.read_tags.gen.ipp"
#include "Simulation.Tags.read_tags_proxy.gen.ipp"

namespace verse { READ_TAGS_PROXY_IMPL() }

TInterfaceInstance<verse::read_tags> verse::Tags::AsReadOnly(TInterfaceInstance<verse::read_tags> TaggedObject)
{
	// An existing read-only object already hides its owner, wrapping it again would only add a hop.
	if (TaggedObject.GetObject()->IsA(verse::read_tags_proxy::StaticClass()))
	{
		return TaggedObject;
	}

	TNonNullPtr<verse::read_tags_proxy> Proxy(NewObject<verse::read_tags_proxy>(verse::GetInstantiationOuter(), NAME_None, verse::GetInstantiationFlags()));
	Proxy->ProxySource.Init(TaggedObject, Proxy);
	return TInterfaceInstance<verse::read_tags>(TNonNullPtr<UObject>(Proxy.Get()));
}
