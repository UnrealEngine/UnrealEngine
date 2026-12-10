// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "KismetNodes/KismetNodeInfoContext.h"

//////////////////////////////////////////////////////////////////////////
// FKismetNodeInfoContext

FKismetNodeInfoContext::FContextPopulator FKismetNodeInfoContext::ContextPopulator = nullptr;

void FKismetNodeInfoContext::SetContextPopulator(FContextPopulator InPopulator)
{
	ContextPopulator = InPopulator;
}

// Context used to aid debugging displays for nodes
FKismetNodeInfoContext::FKismetNodeInfoContext(UEdGraph* SourceGraph)
	: SourceBlueprint(nullptr)
	, ActiveObjectBeingDebugged(nullptr)
{
	if (ContextPopulator)
	{
		ContextPopulator(*this, SourceGraph);
	}
}
