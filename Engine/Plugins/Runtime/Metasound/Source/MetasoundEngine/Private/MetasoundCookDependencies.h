// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

struct FMetasoundFrontendDocument;
namespace UE::Cook { class FCookEventContext; }

namespace Metasound::Engine
{
#if WITH_EDITOR
	// Declares a cooked MetaSound asset's dependencies on the registered node classes its document references, which the cook auto-updates the document against on load.
	void RecordNodeClassCookDependencies(UE::Cook::FCookEventContext& InOutCookContext, const FMetasoundFrontendDocument& InDocument);
#endif // WITH_EDITOR
} // namespace Metasound::Engine
