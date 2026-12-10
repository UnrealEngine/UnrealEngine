// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "IAssetDropTargetProvider.h"
#include "Templates/SharedPointer.h"

class FDragDropOperation;
class FText;
struct FAssetData;

/** UnrealEd implementation of IAssetDropTargetProvider, backed by the UnrealEd drag-drop framework. */
class FAssetDropTargetProvider : public IAssetDropTargetProvider
{
public:
	virtual TArray<FAssetData> GetDroppedAssets(const TSharedPtr<FDragDropOperation>& Operation, bool& bOutRecognized) const override;
	virtual void SetDropFailureTooltip(const TSharedPtr<FDragDropOperation>& Operation, const FText& FailureReason) const override;
	virtual void ResetDropTooltip(const TSharedPtr<FDragDropOperation>& Operation) const override;
};
