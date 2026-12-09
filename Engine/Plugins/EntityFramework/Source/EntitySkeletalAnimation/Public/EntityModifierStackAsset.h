// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseModifierStack.h"
#include "UAF/UAFAssetData.h"

#include "EntityModifierStackAsset.generated.h"


USTRUCT(DisplayName="Verse Modifier Stack", meta=(Hidden))
struct FUAFSystemFactoryAsset_ModifierStack : public FUAFSystemFactoryAsset
{
	GENERATED_BODY()

	FUAFSystemFactoryAsset_ModifierStack(const verse::modifier_stack* InModifierStack) : ModifierStack(InModifierStack)	{}
	FUAFSystemFactoryAsset_ModifierStack() = default;

	virtual bool Validate() const override { return ModifierStack != nullptr; }
	
#if WITH_EDITOR
	virtual void GetObjectReferences(TArray<const UObject*>& OutReferencedObjects) const override { OutReferencedObjects.Add(ModifierStack); }
#endif

	//TObjectPtr<const verse::modifier_stack> ModifierStack; // UHT doesn't support verse types so we have to store as a UObject
	UPROPERTY(EditAnywhere, Category = "Modifier Stack")
	TObjectPtr<const UObject> ModifierStack;
};


