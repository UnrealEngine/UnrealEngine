// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GraphDsl/DslForm.h"

namespace UE::GraphDsl
{
	/** Adds :!pos to unpositioned binds using the shared layered layout. Existing positions are pinned.
	 * Top-level binds and binds one level inside containers are laid out; other forms are unchanged. */
	void InjectAutoLayout(TArray<FDslForm>& Forms);
}
