// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Providers/IAdvancedRenamerProvider.h"
#include "Containers/Array.h"
#include "Templates/Tuple.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Entity.h"

class FString;

// Advanced Renamer provider for verse entities (without use of proxy actors)
class FEntityAdvancedRenamerProvider : public IAdvancedRenamerProvider
{
public:
	FEntityAdvancedRenamerProvider();
	virtual ~FEntityAdvancedRenamerProvider() override;

	void SetEntityList(const TArray<TWeakObjectPtr<verse::entity>>& InEntities);
	verse::entity* GetEntity(int32 InIndex) const;

protected:
	//~ Begin IAdvancedRenamerProvider
	virtual int32 Num() const override;
	virtual bool IsValidIndex(int32 InIndex) const override;
	virtual uint32 GetHash(int32 InIndex) const override;
	virtual FString GetOriginalName(int32 InIndex) const override;
	virtual bool RemoveIndex(int32 InIndex) override;
	virtual bool CanRename(int32 InIndex) const override;

	virtual bool BeginRename() override;
	virtual bool PrepareRename(int32 InIndex, const FString& InNewName) override;
	virtual bool ExecuteRename() override;
	virtual bool EndRename() override;
	//~ End IAdvancedRenamerProvider

	TArray<TWeakObjectPtr<verse::entity>> Entities;
	TArray<TTuple<TWeakObjectPtr<verse::entity>, FString>> EntityToNewNameList;
};
