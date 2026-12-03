// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sensitivity/SensitiveDataServiceRegistry.h"

#include "Algo/Transform.h"
#include "Misc/AssertionMacros.h"

namespace UE::AssetProvenance::Sensitivity
{
void FSensitiveDataServiceRegistry::Register(FName InIdentifier, const TSharedRef<ISensitiveDataStorageService>& InService)
{
	const UE::TWriteScopeLock WriteLock(Lock);
	const bool bAlreadyContained = Services.ContainsByPredicate([InIdentifier](const FSensitiveDataServiceRef& InRef)
	{
		return InRef.Identifier == InIdentifier;
	});
	if (ensure(!bAlreadyContained))
	{
		Services.Emplace(InIdentifier, InService);
	}
}

void FSensitiveDataServiceRegistry::Unregister(FName InIdentifier)
{
	const UE::TWriteScopeLock WriteLock(Lock);
	const int32 Index = Services.IndexOfByPredicate([InIdentifier](const FSensitiveDataServiceRef& InRef)
	{
		return InRef.Identifier == InIdentifier;
	});
	if (ensure(Services.IsValidIndex(Index)))
	{
		Services.RemoveAt(Index);
	}
}

TSharedPtr<ISensitiveDataStorageService> FSensitiveDataServiceRegistry::Find(FName InIdentifier) const
{
	const UE::TReadScopeLock ReadLock(Lock);
	const FSensitiveDataServiceRef* const Found = Services.FindByPredicate([InIdentifier](const FSensitiveDataServiceRef& InRef)
	{
		return InRef.Identifier == InIdentifier;
	});
	return Found ? TSharedPtr<ISensitiveDataStorageService>(Found->Service) : TSharedPtr<ISensitiveDataStorageService>();
}

TArray<FName> FSensitiveDataServiceRegistry::GetNames() const
{
	const UE::TReadScopeLock ReadLock(Lock);
	TArray<FName> Names;
	Algo::Transform(Services, Names, &FSensitiveDataServiceRef::Identifier);
	return Names;
}
}
