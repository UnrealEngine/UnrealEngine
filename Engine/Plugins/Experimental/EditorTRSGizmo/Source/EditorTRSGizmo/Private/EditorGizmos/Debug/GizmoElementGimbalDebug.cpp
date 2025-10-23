// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementGimbalDebug.h"

#include "BaseGizmos/GizmoUtil.h"
#include "EditorGizmos/GizmoRotationUtil.h"
#include "EditorGizmos/GizmoElementGimbal.h"
#include "GizmoElementDebugProvider.h"

TSubclassOf<UGizmoElementBase> UGizmoElementGimbalDebug::GetSupportedElementClass() const
{
	return UGizmoElementGimbal::StaticClass();
}

void UGizmoElementGimbalDebug::DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor) const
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

	const UGizmoElementGimbal* GimbalElement = Cast<UGizmoElementGimbal>(InElement);
	if (!ensure(GimbalElement))
	{
		return;
	}

	const UMaterialInterface* Mtl = GetMaterial();
	if (!ensure(Mtl))
	{
		return;
	}

	UGizmoElementBase::FRenderTraversalState CurrentRenderState(InRenderState);
	if (UpdateRenderStateInternal(GimbalElement, InRenderAPI, FVector::ZeroVector, CurrentRenderState))
	{
		using namespace UE::GizmoRotationUtil;
		
		// decompose rotations
		FRotationDecomposition Decomposition;
		DecomposeRotations(CurrentRenderState.LocalToWorldTransform, GimbalElement->RotationContext, Decomposition);
		
		constexpr FGizmoElementAccessor Accessor;
		int32 Index = 0;
		for (const TObjectPtr<UGizmoElementBase>& Element : Accessor.GetSubElements(*InElement))
		{
			if (Element && Element->GetEnabled() && Element->GetHittableState())
			{
				CurrentRenderState.LocalToWorldTransform.SetRotation(Decomposition.R[Index++]);
				InDebugProvider->DrawHitGeometry(Element, InRenderAPI, CurrentRenderState, InColor);
			}
		}
	}
}
