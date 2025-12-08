// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModelingComponents/Public/Selection/DynamicMeshSelector.h"

#define UE_API SKELETALMESHMODELINGTOOLS_API


class USkeletalMeshModelingToolsEditorMode;

class FSkeletalMeshPreviewDynamicMeshSelector : public FBaseDynamicMeshSelector
{
public:
	
	UE_API virtual IGeometrySelectionTransformer* InitializeTransformation(const FGeometrySelection& Selection) override;
	UE_API virtual void ShutdownTransformation(IGeometrySelectionTransformer* Transformer) override;
	
	TWeakObjectPtr<USkeletalMeshModelingToolsEditorMode> WeakEditorMode;
	
protected:	
	TSharedPtr<FBasicDynamicMeshSelectionTransformer> ActiveTransformer;
	UE_API void CommitMeshTransform();
	
};



class FSkeletalMeshPreviewDynamicMeshSelectorFactory : public IGeometrySelectorFactory
{
public:
	void Init(USkeletalMeshModelingToolsEditorMode* EditorMode);
	
	virtual bool CanBuildForTarget(FGeometryIdentifier TargetIdentifier) const;

	virtual TUniquePtr<IGeometrySelector> BuildForTarget(FGeometryIdentifier TargetIdentifier) const;
protected:
	TWeakObjectPtr<USkeletalMeshModelingToolsEditorMode> WeakEditorMode;
};


#undef UE_API
