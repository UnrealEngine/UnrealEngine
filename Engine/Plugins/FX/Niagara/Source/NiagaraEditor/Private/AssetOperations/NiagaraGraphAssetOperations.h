// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

class UNiagaraGraph;
struct FEdGraphEditAction;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnGraphChanged, const UNiagaraGraph&, const FEdGraphEditAction&);

	/** Published by Niagara graph notifications; listeners filter against their current graphs. */
	FOnGraphChanged& OnGraphChanged();
}
