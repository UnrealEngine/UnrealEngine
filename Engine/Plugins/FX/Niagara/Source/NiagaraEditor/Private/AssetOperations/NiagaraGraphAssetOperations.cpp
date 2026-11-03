// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraGraphAssetOperations.h"

namespace UE::Niagara::AssetOperations
{
	FOnGraphChanged& OnGraphChanged()
	{
		static FOnGraphChanged Delegate;
		return Delegate;
	}
}
