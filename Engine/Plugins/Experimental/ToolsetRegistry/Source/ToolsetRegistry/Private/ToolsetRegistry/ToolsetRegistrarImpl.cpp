// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetRegistrarImpl.h"

#include "ToolsetRegistry/UToolsetRegistry.h"

namespace UE::ToolsetRegistry
{
	bool FToolsetRegistrarImpl::RegisterToolsetClass(UClass* ProviderClass)
	{
		UToolsetRegistry::RegisterToolsetClass(ProviderClass);
		return UToolsetRegistry::IsToolsetClassRegistered(ProviderClass);
	}

	void FToolsetRegistrarImpl::UnregisterToolsetClass(UClass* ProviderClass)
	{
		UToolsetRegistry::UnregisterToolsetClass(ProviderClass);
	}
}
