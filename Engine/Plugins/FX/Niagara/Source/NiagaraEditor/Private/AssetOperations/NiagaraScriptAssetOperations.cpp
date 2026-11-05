// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraScriptAssetOperations.h"

namespace UE::Niagara::AssetOperations
{

FOnDataInterfacesRemoved& OnDataInterfacesRemoved()
{
	static FOnDataInterfacesRemoved Delegate;
	return Delegate;
}

}
