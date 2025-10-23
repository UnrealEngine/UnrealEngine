// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementDebugProvider.h"

#include "BaseGizmos/GizmoElementGroup.h"
#include "BaseGizmos/GizmoUtil.h"
#include "GizmoElementDebugBase.h"
#include "UObject/UObjectIterator.h"

void UGizmoElementDebugProvider::Setup()
{
	for (const UClass* const Class : TObjectRange<UClass>())
	{
		if (!Class->IsChildOf(UGizmoElementDebugBase::StaticClass())
			|| Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}

		if (const UGizmoElementDebugBase* DebugObject = Class->GetDefaultObject<UGizmoElementDebugBase>())
		{
			ElementDebugObjects.Emplace(DebugObject->GetSupportedElementClass(), DebugObject);			
		}
	}
}

void UGizmoElementDebugProvider::Draw(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const
{
	if (InSettings.bDrawHitTarget)
	{
		DrawHitGeometry(InElement, InRenderAPI, InRenderState);
	}
}

void UGizmoElementDebugProvider::DrawHitGeometry(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor) const
{
	if (!ensure(InElement))
	{
		return;
	}

	TObjectPtr<const UGizmoElementDebugBase> DebugObject;
	if (GetDebugObjectForElement(InElement, DebugObject))
	{
		FLinearColor Color = FLinearColor::White;
		Color.A = HitGeometryOpacity;
		DebugObject->DrawHitGeometry(InElement, this, InRenderAPI, InRenderState, Color);
	}
	else
	{
		// UE_LOG(LogTemp, Warning, TEXT("No debug object found for GizmoElement Class %s"), *InElement->GetClass()->GetName());
	}
}

bool UGizmoElementDebugProvider::GetDebugObjectForElement(const UGizmoElementBase* InElement, TObjectPtr<const UGizmoElementDebugBase>& OutDebugObject) const
{
	if (!ensure(InElement))
	{
		return false;
	}

	UClass* ElementClass = InElement->GetClass();
	if (const TObjectPtr<const UGizmoElementDebugBase>* FoundDebugObject = ElementDebugObjects.Find(ElementClass))
	{
		OutDebugObject = *FoundDebugObject;
		return true;
	}

	TArray<TObjectPtr<const UGizmoElementDebugBase>> CandidateDebugObjects;
	CandidateDebugObjects.Reserve(ElementDebugObjects.Num());

	// If not found, find candidates that supports a parent element class
	for (const TPair<TSubclassOf<UGizmoElementBase>, TObjectPtr<const UGizmoElementDebugBase>>& DebugObjectPair : ElementDebugObjects)
	{
		if (ElementClass->IsChildOf(DebugObjectPair.Key))
		{
			CandidateDebugObjects.Emplace(DebugObjectPair.Value);
		}
	}

	if (CandidateDebugObjects.IsEmpty())
	{
		return false;
	}

	// If we have candidates, use the closest match (ie. for class hierarchy A->B->C, for C, if there's a debug object for A and B, this will use B)
	TObjectPtr<const UGizmoElementDebugBase> BestCandidate = nullptr;
	UClass* ParentClass = ElementClass->GetSuperClass();
	while (BestCandidate == nullptr && ParentClass->IsChildOf(UGizmoElementBase::StaticClass()))
	{
		for (const TObjectPtr<const UGizmoElementDebugBase>& CandidateDebugObject : CandidateDebugObjects)
		{
			if (CandidateDebugObject->GetSupportedElementClass() == ParentClass)
			{
				BestCandidate = CandidateDebugObject;
				break;
			}
		}

		ParentClass = ParentClass->GetSuperClass();
	}

	if (ParentClass)
	{
		UE_LOG(LogTemp, Warning, TEXT("No debug object found for GizmoElement Class %s, using %s instead"), *ElementClass->GetName(), *BestCandidate->GetClass()->GetName());

		ElementDebugObjects.Emplace(ElementClass, BestCandidate);
		OutDebugObject = BestCandidate;

		return true;
	}

	return false;
}
