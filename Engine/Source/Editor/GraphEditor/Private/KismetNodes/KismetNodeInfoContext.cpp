// Copyright Epic Games, Inc. All Rights Reserved.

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
