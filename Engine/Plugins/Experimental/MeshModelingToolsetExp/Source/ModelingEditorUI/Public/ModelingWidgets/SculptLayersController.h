// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshLayersController.h"

class MODELINGEDITORUI_API FSculptLayersController : public IMeshLayersController
{
public:
	 FSculptLayersController();

	// get access to the Properties.
	// Warning: do not make modifications to the asset directly, use the controller API
	UMeshSculptLayerProperties* GetProperties() const { return Properties;};
	virtual void SetProperties(UMeshSculptLayerProperties* InProperties) override
	{
		Properties = const_cast<UMeshSculptLayerProperties*>(InProperties);
	};

private:
	TObjectPtr<UMeshSculptLayerProperties> Properties = nullptr;

public:
	
	virtual int32 AddMeshLayer() override;
	virtual bool RemoveMeshLayer(const int32 InLayerIndex) override;
	
	virtual void SetActiveLayer(const int32 InLayerIndex) const override;
	virtual int32 GetActiveLayer() const override;
	
	virtual void SetLayerName(const int32 InLayerIndex, const FName InName) const override;
	virtual FName GetLayerName(const int32 InLayerIndex) const override;
	virtual void SetLayerWeight(const int32 InLayerIndex, const double InWeight, const EPropertyChangeType::Type ChangeType) const override;
	virtual double GetLayerWeight(const int32 InLayerIndex) const override;
	
	virtual int32 GetNumMeshLayers() const override;
	virtual bool MoveLayerInStack(int32 InLayerToMoveIndex, int32 InTargetIndex) override;
	virtual void RefreshLayersStackView() const override;
};