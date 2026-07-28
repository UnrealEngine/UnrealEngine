// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditMode/ConstraintVisualization/ConstraintVisualizationManager.h"

#include "EditMode/ConstraintVisualization/Views/ConstraintVisualizationUtils.h"

namespace UE::ControlRigEditor
{
FConstraintVisualizationManager::FConstraintVisualizationManager()
	: Model()
	, AutoModel(Model)
	, View(Model)
{}

FConstraintVisualizationManager::~FConstraintVisualizationManager() = default;

void FConstraintVisualizationManager::Render(const FSceneView* InView, FViewport* InViewport, FPrimitiveDrawInterface* InPDI) const
{
	ConstraintVisualizationUtils::DrawConstraints(InPDI, Model);
}

bool FConstraintVisualizationManager::HandleClick(FEditorViewportClient* InViewportClient, HHitProxy* HitProxy, const FViewportClick& Click)
{
	return View.HandleClick(InViewportClient, HitProxy, Click);
}
}
