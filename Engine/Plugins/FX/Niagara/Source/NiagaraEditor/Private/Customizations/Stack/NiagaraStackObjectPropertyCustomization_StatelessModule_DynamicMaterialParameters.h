// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticBitArray.h"
#include "Customizations/NiagaraStackObjectPropertyCustomization.h"
#include "UObject/ObjectKey.h"
#include "Utilities/NiagaraDynamicMaterialParameterUtils.h"

#define UE_API NIAGARAEDITOR_API

class FNiagaraEmitterHandleViewModel;
class UNiagaraStackPropertyRow;
class FDetailTreeNode;
struct FExpressionInput;
class FMenuBuilder;
class UMaterial;

class FNiagaraStackObjectPropertyCustomization_StatelessModule_DynamicMaterialParameters
	: public FNiagaraStackObjectPropertyCustomization
{
	using Super = FNiagaraStackObjectPropertyCustomization;

public:
	UE_API FNiagaraStackObjectPropertyCustomization_StatelessModule_DynamicMaterialParameters();

	static UE_API TSharedRef<FNiagaraStackObjectPropertyCustomization> MakeInstance();
	
	UE_API virtual TOptional<TSharedPtr<SWidget>> GenerateNameWidget(UNiagaraStackPropertyRow* PropertyRow) const override;
	UE_API virtual void GenerateContextMenuActions(UNiagaraStackPropertyRow* PropertyRow, FMenuBuilder& MenuBuilder) const override;

private:
	/** Name widget text resolved against the renderer materials it was last built from. */
	struct FNameWidgetCache
	{
		TArray<FObjectKey> MaterialKeys;
		TArray<FString> SourceLabels;
		FText DisplayName;
		FText ToolTip;
		bool bResolved = false;
	};

	FText GetCachedDisplayName(TSharedRef<FNameWidgetCache> Cache, TWeakPtr<FNiagaraEmitterHandleViewModel> WeakEmitterHandleViewModel, int32 ParameterIndex, int32 ParameterChannel) const;
	FText GetCachedToolTip(TSharedRef<FNameWidgetCache> Cache, TWeakPtr<FNiagaraEmitterHandleViewModel> WeakEmitterHandleViewModel, int32 ParameterIndex, int32 ParameterChannel) const;
	void UpdateNameWidgetCache(FNameWidgetCache& Cache, TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel, int32 ParameterIndex, int32 ParameterChannel) const;

	static NiagaraDynamicMaterialParameterUtils::FRendererMaterials GetMaterials(TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel);
	UE_API FText GetDisplayNameForDynamicMaterialParameter(TConstArrayView<UMaterial*> Materials, int32 ParameterIndex, int32 ParameterChannel, FText& OutTooltip,
		TConstArrayView<NiagaraDynamicMaterialParameterUtils::FMaterialSource> MaterialSources = {}, TConstArrayView<FString> SourceLabels = {}) const;
	UE_API TOptional<float> TryGetDefaultValueForDynamicMaterialParameter(TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel, int32 ParameterIndex, int32 ParameterChannel) const;

	UE_API void GetChannelUsedBitMask(FExpressionInput* Input, TStaticBitArray<4>& ChannelUsedMask) const;
	UE_API void GetParameterIndexAndChannel(TSharedRef<FDetailTreeNode> DetailTreeNode, int32& OutParameterIndex, int32& OutParameterChannel) const;

private:
	TMap<FName, int32> ParameterIndexMap;
	TMap<FName, int32> ParameterChannelMap;
};

#undef UE_API
