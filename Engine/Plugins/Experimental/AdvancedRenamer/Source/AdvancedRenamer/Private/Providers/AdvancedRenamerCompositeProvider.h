// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Providers/IAdvancedRenamerProvider.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"


// Aggregates multiple providers, so a selection of multiple types of objects (e.g. actors + verse entities) can be renamed in one Batch Renamer
class FAdvancedRenamerCompositeProvider : public IAdvancedRenamerProvider
{
public:
	void AddProvider(const TSharedRef<IAdvancedRenamerProvider>& InProvider);

	//~ Begin IAdvancedRenamerProvider
	virtual int32 Num() const override;
	virtual bool IsValidIndex(int32 InIndex) const override;
	virtual uint32 GetHash(int32 InIndex) const override;
	virtual FString GetOriginalName(int32 InIndex) const override;
	virtual bool RemoveIndex(int32 InIndex) override;
	virtual bool CanRename(int32 InIndex) const override;
	virtual bool PrepareRename(int32 InIndex, const FString& InNewName) override;
	virtual bool BeginRename() override;
	virtual bool ExecuteRename() override;
	virtual bool EndRename() override;
	//~ End IAdvancedRenamerProvider

private:
	//Maps InFlatIndex to a sub-provider index, writing the local index within that provider.
	int32 ResolveIndex(int32 InFlatIndex, int32& OutLocalIndex) const;

	TArray<TSharedRef<IAdvancedRenamerProvider>> SubProviders;
};
