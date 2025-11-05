// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportInteractionsUtilities.h"

#include "EditorDragTools/BoxSelectInteraction.h"
#include "EditorDragTools/DuplicateDragSelectionInteraction.h"
#include "EditorDragTools/FrustumSelectInteraction.h"
#include "EditorDragTools/MeasureToolInteraction.h"
#include "EditorDragTools/MoveCameraWithObjectInteraction.h"
#include "ViewportInteractions/ViewportCameraRotateInteraction.h"
#include "ViewportInteractions/ViewportCameraSpeedMouseWheelInteraction.h"
#include "ViewportInteractions/ViewportCameraTranslateInteraction.h"
#include "ViewportInteractions/ViewportDollyInteraction.h"
#include "ViewportInteractions/ViewportFOVInteraction.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "ViewportInteractions/ViewportMoveYawInteraction.h"
#include "ViewportInteractions/ViewportOrbitInteraction.h"
#include "ViewportInteractions/ViewportOrthoPanInteraction.h"
#include "ViewportInteractions/ViewportPanInteraction.h"
#include "ViewportInteractions/ViewportViewAngleInteraction.h"
#include "ViewportInteractions/ViewportZoomInteraction.h"

void UE::Editor::ViewportInteractions::AddDefaultCameraMovementInteractions(
	UViewportInteractionsBehaviorSource* InInteractionsBehaviorSource
)
{
	if (InInteractionsBehaviorSource)
	{
		InInteractionsBehaviorSource->AddInteractions(
			{UViewportCameraSpeedMouseWheelInteraction::StaticClass(),
				UViewportOrbitInteraction::StaticClass(),
				UViewportMoveYawInteraction::StaticClass(),
				UViewportMovePanInteraction::StaticClass(),
				UViewportTrackpadPanInteraction::StaticClass(),
				UViewportViewAngleInteraction::StaticClass(),
				UViewportOrthoPanInteraction::StaticClass(),
				UViewportPanInteraction::StaticClass(),
				UViewportDollyInteraction::StaticClass(),
				UViewportZoomInteraction::StaticClass(),
				UViewportCameraTranslateInteraction::StaticClass(),
				UViewportCameraRotateInteraction::StaticClass(),
				UViewportFOVInteraction::StaticClass() }
		);
	}
}

void UE::Editor::ViewportInteractions::AddDefaultDragToolsInteractions(UViewportInteractionsBehaviorSource* InInteractionsBehaviorSource)
{
	InInteractionsBehaviorSource->AddInteraction<UFrustumSelectInteraction>();
	InInteractionsBehaviorSource->AddInteraction<UBoxSelectInteraction>();
	InInteractionsBehaviorSource->AddInteraction<UMeasureToolInteraction>();
	InInteractionsBehaviorSource->AddInteraction<UDuplicateDragSelectionInteraction>();
	InInteractionsBehaviorSource->AddInteraction<UMoveCameraWithObjectInteraction>();
}
