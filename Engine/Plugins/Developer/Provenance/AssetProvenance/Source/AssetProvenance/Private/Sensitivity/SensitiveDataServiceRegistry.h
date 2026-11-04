// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Sensitivity/Data/SensitiveDataServiceRef.h"
#include "Sensitivity/ISensitiveDataServiceRegistry.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenance::Sensitivity
{
/** Owned by the AssetProvenance module. */
class FSensitiveDataServiceRegistry : public ISensitiveDataServiceRegistry, public FNoncopyable
{
public:

	//~ Begin ISensitiveDataServiceRegistry Interface
	virtual void Register(FName InIdentifier, const TSharedRef<ISensitiveDataStorageService>& InService) override;
	virtual void Unregister(FName InIdentifier) override;
	virtual TSharedPtr<ISensitiveDataStorageService> Find(FName InIdentifier) const override;
	virtual TArray<FName> GetNames() const override;
	//~ End ISensitiveDataServiceRegistry Interface

private:

	/** In registration order. */
	TArray<FSensitiveDataServiceRef> Services;
};
}
