// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementArrowDebug.h"

#include "BaseGizmos/GizmoElementArrow.h"

TSubclassOf<UGizmoElementBase> UGizmoElementArrowDebug::GetSupportedElementClass() const
{
	return UGizmoElementArrow::StaticClass();
}

void UGizmoElementArrowDebug::DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor) const
{
	if (!ensure(InRenderAPI)
		|| !ensure(InElement))
	{
		return;
	}

	if (!InElement->GetHittableState() || !InElement->GetEnabled())
	{
		return;
	}

	const UGizmoElementArrow* ArrowElement = Cast<UGizmoElementArrow>(InElement);
	if (!ensure(ArrowElement))
	{
		return;
	}

	const UMaterialInterface* Mtl = GetMaterial();
	if (!ensure(Mtl))
	{
		return;
	}

	UGizmoElementBase::FRenderTraversalState CurrentRenderState(InRenderState);
	UpdateRenderState(InElement, InRenderAPI, FVector::ZeroVector, CurrentRenderState);

	Super::DrawHitGeometry(InElement, InDebugProvider, InRenderAPI, CurrentRenderState, InColor);
}

bool UGizmoElementArrowDebug::UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	const UGizmoElementArrow* ArrowElement = Cast<UGizmoElementArrow>(InElement);
	if (!ensure(ArrowElement))
	{
		return false;
	}

	const FVector LocalCenter = ArrowElement->GetBase();

	return UpdateRenderStateInternal(ArrowElement, InRenderAPI, LocalCenter, InOutRenderState);
}
