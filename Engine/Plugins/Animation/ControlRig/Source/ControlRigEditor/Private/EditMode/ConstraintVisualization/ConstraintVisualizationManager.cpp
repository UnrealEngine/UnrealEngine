// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditMode/ConstraintVisualization/ConstraintVisualizationManager.h"

#include "EditMode/ConstraintVisualization/Views/ConstraintVisualizationUtils.h"
#include "EditorViewportClient.h"
#include "UnrealClient.h"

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
	// Constraint visualization is an editor-only overlay, so skip it when the viewport is in Game View.
	if (InViewport)
	{
		if (const FEditorViewportClient* EditorViewportClient = static_cast<FEditorViewportClient*>(InViewport->GetClient()))
		{
			if (EditorViewportClient->IsInGameView())
			{
				return;
			}
		}
	}

	ConstraintVisualizationUtils::DrawConstraints(InPDI, Model);
}

bool FConstraintVisualizationManager::HandleClick(FEditorViewportClient* InViewportClient, HHitProxy* HitProxy, const FViewportClick& Click)
{
	return View.HandleClick(InViewportClient, HitProxy, Click);
}
}
