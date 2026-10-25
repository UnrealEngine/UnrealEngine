// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISceneOutlinerMode.h"
#include "SceneOutlinerDragDrop.h"

FSceneOutlinerDragValidationInfo ISceneOutlinerMode::ValidateDrop(const ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload) const { return FSceneOutlinerDragValidationInfo::Invalid(); }
