// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SCompositePassTree.h"

class UCompositeLayerSceneCapture;

/** ICompositePassListOwner implementation for UCompositeLayerSceneCapture that manages its pass list */
class FCompositeSceneCapturePassListOwner : public ICompositePassListOwner
{
public:
	FCompositeSceneCapturePassListOwner(const TWeakObjectPtr<UCompositeLayerSceneCapture>& InSceneCapture)
		: SceneCapture(InSceneCapture)
	{ }

	//~ ICompositePassListOwner interface
	
public:
	virtual bool IsObjectValid() override;
	virtual TStrongObjectPtr<UObject> GetObject() override;
	virtual bool IsPassListPropertyName(const FName& InPropertyName) override;

	virtual bool IsValidPassIndex(int32 InGroupIndex, int32 InPassIndex) override;
	virtual UCompositePassBase* GetPass(int32 InGroupIndex, int32 InPassIndex) override;
	virtual int32 GetNumGroups() const override { return INDEX_NONE; }
	virtual TArray<TObjectPtr<UCompositePassBase>>& GetPassesForGroup(int32 InGroupIndex) override;
	
	virtual FString GetGroupFilterString(int32 InGroupIndex) override { return TEXT(""); }
	virtual const FSlateBrush* GetGroupIcon(int32 InGroupIndex) override { return nullptr; }
	virtual FText GetGroupDisplayName(int32 InGroupIndex) override { return FText::GetEmpty(); }
	virtual FGroupFilterConfig GetGroupFilterConfig(int32 InGroupIndex) override { return FGroupFilterConfig(); }

	virtual int32 GetDefaultGroupForNewPass(const UClass* InPassClass) const override { return INDEX_NONE; }
	virtual bool CanAddPass(const UClass* InPassClass, int32 InGroupIndex, int32 InPassIndex) const override;
	virtual int32 AddPass(const UClass* InPassClass, int32 InGroupIndex, int32 InPassIndex) override;
	virtual TArray<int32> CopyPasses(const TArray<UCompositePassBase*>& InPassesToCopy, int32 InGroupIndex, int32 InPassIndex) override;
	virtual void MovePass(int32 InSourceGroupIndex, int32 InSourcePassIndex, int32 InDestGroupIndex, int32 InDestPassIndex) override;
	virtual void RemovePasses(int32 InGroupIndex, const TArray<int32>& InPassIndices) override;
	
	//~ EndICompositePassListOwner interface
	
private:
	/** The scene capture UObject whose pass list is being provided */
	TWeakObjectPtr<UCompositeLayerSceneCapture> SceneCapture;
};
