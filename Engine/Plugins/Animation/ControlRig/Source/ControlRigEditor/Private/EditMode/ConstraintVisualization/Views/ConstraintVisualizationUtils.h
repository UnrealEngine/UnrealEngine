// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FPrimitiveDrawInterface;

namespace UE::ControlRigEditor
{
class FConstraintVisualizationModel;
}

namespace UE::ControlRigEditor::ConstraintVisualizationUtils
{
/** Draws each visualized constraint held by InModel: a dot on the parent and child, joined by a line. */
void DrawConstraints(FPrimitiveDrawInterface* PDI, const FConstraintVisualizationModel& InModel);
}
