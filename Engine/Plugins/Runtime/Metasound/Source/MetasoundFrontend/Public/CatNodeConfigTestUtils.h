// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetasoundFrontendDocument.h"
#include "StructUtils/InstancedStruct.h"

namespace Metasound::Test::CatNodeConfig
{
	// A node of InClass that presents InInterface, as a node the builder retyped would.
	inline FMetasoundFrontendNode MakeNodePresenting(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendClassInterface& InInterface)
	{
		FMetasoundFrontendNode Node(InClass, TInstancedStruct<FMetaSoundFrontendNodeConfiguration>());
		Node.ClassInterfaceOverride = TInstancedStruct<FMetasoundFrontendClassInterface>::Make(InInterface);
		Node.Interface = FMetasoundFrontendNodeInterface(InInterface);
		return Node;
	}
} // namespace Metasound::Test::CatNodeConfig

#endif // WITH_DEV_AUTOMATION_TESTS
