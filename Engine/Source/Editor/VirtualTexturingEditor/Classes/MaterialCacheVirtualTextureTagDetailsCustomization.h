// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "IDetailCustomization.h"
#include "Input/Reply.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class IDetailLayoutBuilder;
class UMaterial;
class UMaterialCacheVirtualTextureTag;
class UMaterialFunctionInterface;

class FMaterialCacheVirtualTextureTagDetailsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

protected:
	FMaterialCacheVirtualTextureTagDetailsCustomization();

	bool IsRecompileDependentMaterialsEnabled() const;
	FReply RecompileDependentMaterials() const;

private:
	void FindDependents(UMaterialCacheVirtualTextureTag* InTag, TArray<UMaterial*>& OutMaterials, TArray<UMaterialFunctionInterface*>& OutFunctions) const;

	TWeakObjectPtr<UMaterialCacheVirtualTextureTag> Tag;
};
