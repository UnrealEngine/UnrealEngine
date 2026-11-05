// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"

class UNiagaraDataInterface;
class UNiagaraGraph;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDataInterfacesRemoved, const UNiagaraGraph&, const TArray<UNiagaraDataInterface*>&);

	/** Broadcasts after recursive input removal with a non-empty list of removed DIs. */
	FOnDataInterfacesRemoved& OnDataInterfacesRemoved();
}
