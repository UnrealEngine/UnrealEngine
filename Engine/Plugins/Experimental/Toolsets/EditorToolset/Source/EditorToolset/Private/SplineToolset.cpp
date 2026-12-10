// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SplineToolset.h"

#include "EditorToolsetHelpers.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "SplineToolset"

namespace
{
	ESplineCoordinateSpace::Type ToCoordinateSpace(bool bWorldSpace)
	{
		return bWorldSpace ? ESplineCoordinateSpace::World : ESplineCoordinateSpace::Local;
	}
}

TArray<FSplinePointInfo> USplineToolset::GetSplinePoints(USplineComponent* Spline)
{
	TArray<FSplinePointInfo> Points;
	if (!Spline)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Spline must not be null."));
		return Points;
	}
	UE::EditorToolset::ReconcileWorldTransform(Spline);
	const ESplineCoordinateSpace::Type Local = ESplineCoordinateSpace::Local;
	const ESplineCoordinateSpace::Type World = ESplineCoordinateSpace::World;
	const int32 NumPoints = Spline->GetNumberOfSplinePoints();
	Points.Reserve(NumPoints);
	for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
	{
		FSplinePointInfo& Point = Points.AddDefaulted_GetRef();
		Point.Index = PointIndex;
		Point.LocalLocation = Spline->GetLocationAtSplinePoint(PointIndex, Local);
		Point.WorldLocation = Spline->GetLocationAtSplinePoint(PointIndex, World);
		Point.ArriveTangent = Spline->GetArriveTangentAtSplinePoint(PointIndex, Local);
		Point.LeaveTangent = Spline->GetLeaveTangentAtSplinePoint(PointIndex, Local);
		Point.Type = Spline->GetSplinePointType(PointIndex);
	}
	return Points;
}

void USplineToolset::SetSplinePointLocation(
	USplineComponent* Spline, int32 Index, const FVector& Location, bool bWorldSpace)
{
	if (!RequireEditableSpline(Spline) || !RequirePointIndex(Spline, Index))
	{
		return;
	}
	EditSpline(Spline, LOCTEXT("SetSplinePointLocation", "Set Spline Point Location"), [&]()
	{
		Spline->SetLocationAtSplinePoint(
			Index, Location, ToCoordinateSpace(bWorldSpace), /*bUpdateSpline=*/ false);
	});
}

void USplineToolset::SetSplinePointTangents(
	USplineComponent* Spline, int32 Index, const FVector& ArriveTangent,
	const FVector& LeaveTangent, bool bWorldSpace)
{
	if (!RequireEditableSpline(Spline) || !RequirePointIndex(Spline, Index))
	{
		return;
	}
	EditSpline(Spline, LOCTEXT("SetSplinePointTangents", "Set Spline Point Tangents"), [&]()
	{
		Spline->SetTangentsAtSplinePoint(
			Index, ArriveTangent, LeaveTangent, ToCoordinateSpace(bWorldSpace),
			/*bUpdateSpline=*/ false);
	});
}

void USplineToolset::SetSplinePointType(
	USplineComponent* Spline, int32 Index, TEnumAsByte<ESplinePointType::Type> Type)
{
	if (!RequireEditableSpline(Spline) || !RequirePointIndex(Spline, Index))
	{
		return;
	}
	EditSpline(Spline, LOCTEXT("SetSplinePointType", "Set Spline Point Type"), [&]()
	{
		Spline->SetSplinePointType(Index, Type, /*bUpdateSpline=*/ false);
	});
}

void USplineToolset::AddSplinePoint(
	USplineComponent* Spline, int32 Index, const FVector& Location, bool bWorldSpace)
{
	if (!RequireEditableSpline(Spline))
	{
		return;
	}
	const int32 NumPoints = Spline->GetNumberOfSplinePoints();
	if (Index < 0 || Index > NumPoints)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Index %d is out of range: the spline has %d points, so it must be from 0 to %d."),
			Index, NumPoints, NumPoints));
		return;
	}
	EditSpline(Spline, LOCTEXT("AddSplinePoint", "Add Spline Point"), [&]()
	{
		Spline->AddSplinePointAtIndex(
			Location, Index, ToCoordinateSpace(bWorldSpace), /*bUpdateSpline=*/ false);
	});
}

void USplineToolset::RemoveSplinePoint(USplineComponent* Spline, int32 Index)
{
	if (!RequireEditableSpline(Spline) || !RequirePointIndex(Spline, Index))
	{
		return;
	}
	// Spline users such as the Cine Camera Rig Rail read the first and last point unchecked. The
	// spline visualizer refuses the same edit.
	if (Spline->GetNumberOfSplinePoints() == 1)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' has only one point, and a spline must keep at least one."),
			*Spline->GetPathName()));
		return;
	}
	EditSpline(Spline, LOCTEXT("RemoveSplinePoint", "Remove Spline Point"), [&]()
	{
		Spline->RemoveSplinePoint(Index, /*bUpdateSpline=*/ false);
	});
}

bool USplineToolset::RequireEditableSpline(USplineComponent* Spline)
{
	if (!Spline)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Spline must not be null."));
		return false;
	}
	if (!UE::EditorToolset::RequireEditable(Spline))
	{
		return false;
	}
	// A template's points reach its instances only through archetype propagation, which these
	// tools don't perform.
	if (Spline->IsTemplate())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is a default component, not a spline placed in a level. Only the points ")
			TEXT("of a placed spline can be edited."), *Spline->GetPathName()));
		return false;
	}
	// A preview scene's actors are rebuilt from their asset, such as a Blueprint, so an edit here
	// would be lost.
	const UWorld* World = Spline->GetWorld();
	if (World && World->WorldType == EWorldType::EditorPreview)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' belongs to an editor preview scene, such as the Blueprint editor's. Only ")
			TEXT("the points of a placed spline can be edited."), *Spline->GetPathName()));
		return false;
	}
	// An edit here would be kept as an override that replaces the construction script's points
	// from then on. The spline visualizer refuses the same edit.
	if (Spline->bModifiedByConstructionScript)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("The points of '%s' are generated by its actor's construction script. Change ")
			TEXT("the construction script or its inputs instead."),
			*Spline->GetPathName()));
		return false;
	}
	return true;
}

bool USplineToolset::RequirePointIndex(const USplineComponent* Spline, int32 Index)
{
	const int32 NumPoints = Spline->GetNumberOfSplinePoints();
	if (Index < 0 || Index >= NumPoints)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Index %d is out of range: the spline has %d points."), Index, NumPoints));
		return false;
	}
	return true;
}

void USplineToolset::EditSpline(
	USplineComponent* Spline, const FText& Description, TFunctionRef<void()> Edit)
{
	// World-space edits are computed against the world transform, and UpdateSpline measures the
	// spline at its world scale, so both need it current.
	UE::EditorToolset::ReconcileWorldTransform(Spline);
	const FScopedTransaction Transaction(Description);
	// Modify records nothing for an object without this flag, such as a spline a generator
	// created at runtime, and the edit could not be undone. A component a construction script
	// created is recorded through its owning actor instead, so the owner needs the flag too.
	Spline->SetFlags(RF_Transactional);
	if (Spline->IsCreatedByConstructionScript())
	{
		if (AActor* Owner = Spline->GetOwner())
		{
			Owner->SetFlags(RF_Transactional);
		}
	}
	Spline->Modify();
	Edit();
	Spline->UpdateSpline();
	// Keeps the edited points when the actor's construction script reruns.
	Spline->bSplineHasBeenEdited = true;

	for (const FName& PropertyName : USplineComponent::GetSplinePropertyNames())
	{
		if (FProperty* Property =
			FindFProperty<FProperty>(USplineComponent::StaticClass(), PropertyName))
		{
			FPropertyChangedEvent PropertyChangedEvent(Property);
			Spline->PostEditChangeProperty(PropertyChangedEvent);
		}
	}
	if (AActor* Owner = Spline->GetOwner())
	{
		Owner->PostEditMove(/*bFinished=*/ true);
	}
}

#undef LOCTEXT_NAMESPACE
