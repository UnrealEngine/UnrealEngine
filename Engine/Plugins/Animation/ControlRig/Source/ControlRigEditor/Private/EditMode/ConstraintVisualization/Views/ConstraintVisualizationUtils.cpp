// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditMode/ConstraintVisualization/Views/ConstraintVisualizationUtils.h"

#include "EditMode/ConstraintVisualization/ConstraintVisualizationHitProxy.h"
#include "EditMode/ConstraintVisualization/Data/ConstraintVisualizationParameters.h"
#include "EditMode/ConstraintVisualization/Models/ConstraintVisualizationModel.h"
#include "EditMode/ControlRigEditModeSettings.h"

#include "ConstraintsManager.h"
#include "SceneManagement.h"
#include "Transform/TransformConstraint.h"

namespace UE::ControlRigEditor::ConstraintVisualizationUtils::Detail
{
class FScopedHitProxy
{
	FPrimitiveDrawInterface& PDI;
public:
	
	FScopedHitProxy(UTickableTransformConstraint& InConstraint, FPrimitiveDrawInterface& InPDI)
		: PDI(InPDI)
	{
		if (PDI.IsHitTesting()) // Avoid allocations when we're not hit-testing
		{
			PDI.SetHitProxy(new HConstraintVisualizationProxy(&InConstraint));
		}
	}
	
	~FScopedHitProxy()
	{
		if (PDI.IsHitTesting())
		{
			PDI.SetHitProxy(nullptr);
		}
	}
};

static void DrawConstraint(UTickableTransformConstraint& InConstraint, bool bHighlighted, const FConstraintVisualizationParameters& InParameters, FPrimitiveDrawInterface& PDI)
{
	const FLinearColor LineColor = bHighlighted ? InParameters.HighlightLineColor : InParameters.LineColor;

	const FVector ParentLocation = InConstraint.GetParentGlobalTransform().GetLocation();
	const FVector ChildLocation = InConstraint.GetChildGlobalTransform().GetLocation();

	// The hit proxy makes the dots and line clickable; it is routed back via FConstraintVisualizationView.
	const FScopedHitProxy HitProxy(InConstraint, PDI);
	PDI.DrawPoint(ParentLocation, InParameters.ParentColor, InParameters.ParentDotSize, SDPG_Foreground);
	PDI.DrawPoint(ChildLocation, InParameters.ChildColor, InParameters.ChildDotSize, SDPG_Foreground);
	PDI.DrawLine(ParentLocation, ChildLocation, LineColor, SDPG_Foreground, InParameters.LineThickness);
}
}

namespace UE::ControlRigEditor::ConstraintVisualizationUtils
{
void DrawConstraints(FPrimitiveDrawInterface* PDI, const FConstraintVisualizationModel& InModel)
{
	if (!PDI)
	{
		return;
	}

	const FConstraintVisualizationParameters& Parameters = UControlRigEditModeSettings::Get()->GetConstraintVisualizationConfig().VisualizationParameters;
	for (const TWeakObjectPtr<UTickableConstraint>& ConstraintPtr : InModel.GetVisualizedConstraints())
	{
		UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(ConstraintPtr.Get());
		if (Constraint && Constraint->IsValid())
		{
			Detail::DrawConstraint(*Constraint, InModel.IsConstraintHighlighted(Constraint), Parameters, *PDI);
		}
	}
}
}
