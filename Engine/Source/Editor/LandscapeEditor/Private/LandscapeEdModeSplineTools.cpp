// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "EngineDefines.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "InputCoreTypes.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "CollisionQueryParams.h"
#include "Components/MeshComponent.h"
#include "Exporters/Exporter.h"
#include "Editor/UnrealEdEngine.h"
#include "UObject/PropertyPortFlags.h"
#include "EngineUtils.h"
#include "EditorUndoClient.h"
#include "UnrealWidgetFwd.h"
#include "EditorModeManager.h"
#include "UnrealEdGlobals.h"
#include "EditorViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "LandscapeToolInterface.h"
#include "LandscapeProxy.h"
#include "LandscapeSplineActor.h"
#include "ILandscapeSplineInterface.h"
#include "LandscapeEdMode.h"
#include "ScopedTransaction.h"
#include "LandscapeRender.h"
#include "LandscapeSplineProxies.h"
#include "PropertyEditorModule.h"
#include "LandscapeSplineImportExport.h"
#include "LandscapeSplinesComponent.h"
#include "LandscapeSplineSegment.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSelection.h"
#include "ControlPointMeshComponent.h"
#include "Algo/AnyOf.h"
#include "Algo/Copy.h"
#include "GizmoEdModeInterface.h"
#include "HAL/PlatformApplicationMisc.h"
#include "UnrealExporter.h"
#include "UnrealWidget.h"


#define LOCTEXT_NAMESPACE "Landscape"

//
// FLandscapeToolSplines
//
class FLandscapeToolSplines : public FLandscapeTool, public FEditorUndoClient
{
public:
	FLandscapeToolSplines(FEdModeLandscape* InEdMode)
		: EdMode(InEdMode)
		, LandscapeInfo(nullptr)
		, SplineSelection(nullptr)
		, bRevalidateSplineSelection(false)
		, DraggingTangent_Segment(nullptr)
		, DraggingTangent_Length(0.0f)
		, DraggingTangent_CacheCoordSpace(ECoordSystem::COORD_None)
		, DraggingTangent_End(false)
		, bMovingControlPoint(false)
		, bAutoRotateOnJoin(true)
		, bAlwaysRotateForward(false)
		, bAutoChangeConnectionsOnMove(true)
		, bDeleteLooseEnds(false)
		, bCopyMeshToNewControlPoint(false)
		, bAllowDuplication(true)
		, bDuplicatingControlPoint(false)
		, bUpdatingAddSegment(false)
		, DuplicateDelay(0)
		, DuplicateDelayAccumulatedDrag(FVector::ZeroVector)
		, DuplicateCachedRotation(FRotator::ZeroRotator)
		, DuplicateCacheSplitSegmentParam(0.0f)
		, DuplicateCacheSplitSegmentTangentLenStart(0.0f)
		, DuplicateCacheSplitSegmentTangentLenEnd(0.0f)
		, DuplicateCacheSplitSegmentTangentLen(0.0f)
	{
		// Register to update when an undo/redo operation has been called to update our list of actors
		GEditor->RegisterForUndo(this);
	}

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddReferencedObject(LandscapeInfo);
		Collector.AddReferencedObject(SplineSelection);
		Collector.AddReferencedObject(DraggingTangent_Segment);
	}

	~FLandscapeToolSplines()
	{
		// GEditor is invalid at shutdown as the object system is unloaded before the landscape module.
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			// Remove undo delegate
			GEditor->UnregisterForUndo(this);
		}

		FWorldDelegates::OnWorldCleanup.Remove(OnWorldCleanupHandle);
	}

	virtual const TCHAR* GetToolName() const override { return TEXT("Splines"); }
	virtual FText GetDisplayName() const override { return NSLOCTEXT("UnrealEd", "LandscapeMode_Splines", "Splines"); };
	virtual FText GetDisplayMessage() const override { return NSLOCTEXT("UnrealEd", "LandscapeMode_Splines_Message", "Create a Landscape Spline to carve your landscape, modify blendmasks and deform meshes into roads and other linear features.  Spline mesh settings can be found in the details panel when you have  segments selected."); };

	virtual void SetEditRenderType() override { GLandscapeEditRenderMode = ELandscapeEditRenderMode::None | (GLandscapeEditRenderMode & ELandscapeEditRenderMode::BitMaskForMask); }
	virtual bool SupportsMask() const override { return false; }

	void AddSegment(ULandscapeSplineControlPoint* Start, ULandscapeSplineControlPoint* End, bool bAutoRotateStart, bool bAutoRotateEnd)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_AddSegment", "Add Landscape Spline Segment"));

		if (Start == End)
		{
			//UE_LOGF( "Can't join spline control point to itself." );
			return;
		}

		if (Start->GetOuterULandscapeSplinesComponent() != End->GetOuterULandscapeSplinesComponent())
		{
			//UE_LOGF( "Can't join spline control points across different terrains." );
			return;
		}

		for (const FLandscapeSplineConnection& Connection : Start->ConnectedSegments)
		{
			// if the *other* end on the connected segment connects to the "end" control point...
			if (Connection.GetFarConnection().ControlPoint == End)
			{
				//UE_LOGF( "Spline control points already joined connected!" );
				return;
			}
		}

		ULandscapeSplinesComponent* SplinesComponent = Start->GetOuterULandscapeSplinesComponent();
		SplinesComponent->Modify();
		Start->Modify();
		End->Modify();

		ULandscapeSplineSegment* NewSegment = NewObject<ULandscapeSplineSegment>(SplinesComponent, NAME_None, RF_Transactional);
		SplinesComponent->Segments.Add(NewSegment);

		NewSegment->Connections[0].ControlPoint = Start;
		NewSegment->Connections[1].ControlPoint = End;

		NewSegment->Connections[0].SocketName = Start->GetBestConnectionTo(End->Location);
		NewSegment->Connections[1].SocketName = End->GetBestConnectionTo(Start->Location);

		FVector StartLocation; FRotator StartRotation;
		Start->GetConnectionLocationAndRotation(NewSegment->Connections[0].SocketName, StartLocation, StartRotation);
		FVector EndLocation; FRotator EndRotation;
		End->GetConnectionLocationAndRotation(NewSegment->Connections[1].SocketName, EndLocation, EndRotation);

		// Set up tangent lengths
		NewSegment->Connections[0].TangentLen = static_cast<float>((EndLocation - StartLocation).Size());
		NewSegment->Connections[1].TangentLen = NewSegment->Connections[0].TangentLen;

		NewSegment->AutoFlipTangents();

		// set up other segment options
		ULandscapeSplineSegment* CopyFromSegment = nullptr;
		if (Start->ConnectedSegments.Num() > 0)
		{
			CopyFromSegment = Start->ConnectedSegments[0].Segment;
		}
		else if (End->ConnectedSegments.Num() > 0)
		{
			CopyFromSegment = End->ConnectedSegments[0].Segment;
		}
		else
		{
			// Use defaults
		}

		if (CopyFromSegment != nullptr)
		{
			NewSegment->LayerName = CopyFromSegment->LayerName;
			NewSegment->SplineMeshes = CopyFromSegment->SplineMeshes;
			NewSegment->LDMaxDrawDistance = CopyFromSegment->LDMaxDrawDistance;
			NewSegment->bRaiseTerrain = CopyFromSegment->bRaiseTerrain;
			NewSegment->bLowerTerrain = CopyFromSegment->bLowerTerrain;
			NewSegment->bPlaceSplineMeshesInStreamingLevels = CopyFromSegment->bPlaceSplineMeshesInStreamingLevels;
			NewSegment->BodyInstance = CopyFromSegment->BodyInstance;
			NewSegment->bCastShadow = CopyFromSegment->bCastShadow;
			NewSegment->TranslucencySortPriority = CopyFromSegment->TranslucencySortPriority;
			NewSegment->RuntimeVirtualTextures = CopyFromSegment->RuntimeVirtualTextures;
			NewSegment->VirtualTextureLodBias = CopyFromSegment->VirtualTextureLodBias;
			NewSegment->VirtualTextureCullMips = CopyFromSegment->VirtualTextureCullMips;
			NewSegment->VirtualTextureRenderPassType = CopyFromSegment->VirtualTextureRenderPassType;
			NewSegment->bRenderCustomDepth = CopyFromSegment->bRenderCustomDepth;
			NewSegment->CustomDepthStencilWriteMask = CopyFromSegment->CustomDepthStencilWriteMask;
			NewSegment->CustomDepthStencilValue = CopyFromSegment->CustomDepthStencilValue;
		}

		Start->ConnectedSegments.Add(FLandscapeSplineConnection(NewSegment, 0));
		End->ConnectedSegments.Add(FLandscapeSplineConnection(NewSegment, 1));

		bool bUpdatedStart = false;
		bool bUpdatedEnd = false;
		if (bAutoRotateStart)
		{
			Start->AutoCalcRotation(bAlwaysRotateForward);
			Start->UpdateSplinePoints();
			bUpdatedStart = true;
		}
		if (bAutoRotateEnd)
		{
			End->AutoCalcRotation(bAlwaysRotateForward);
			End->UpdateSplinePoints();
			bUpdatedEnd = true;
		}

		// Control points' points are currently based on connected segments, so need to be updated.
		if (!bUpdatedStart && Start->Mesh)
		{
			Start->UpdateSplinePoints();
		}
		if (!bUpdatedEnd && End->Mesh)
		{
			End->UpdateSplinePoints();
		}

		// If we've called UpdateSplinePoints on either control point it will already have called UpdateSplinePoints on the new segment
		if (!(bUpdatedStart || bUpdatedEnd))
		{
			NewSegment->UpdateSplinePoints();
		}

		// Adding a segment will change the linear navigation path, reset it
		SplineSelection->ResetNavigationPath();
		SplineSelection->SelectNavigationControlPoint(Start);
	}

	void FlipSelectedSplineSegments()
	{
		for (ULandscapeSplineSegment* Segment : SplineSelection->GetSelectedSplineSegments())
		{
			FlipSegment(Segment);
		}
		EdMode->AutoUpdateDirtyLandscapeSplines();
	}

	// called when alt-dragging a newly added end segment
	bool UpdateAddSegment(ULandscapeSplineControlPoint* ControlPoint, FVector Location)
	{
		if (ControlPoint->ConnectedSegments.Num() != 1)
		{
			return false;
		}

		ULandscapeSplineSegment* Segment = ControlPoint->ConnectedSegments[0].Segment;
		bool bAutoRotateStart = ControlPoint == Segment->Connections[0].ControlPoint ? false : bAutoRotateOnJoin;
		bool bAutoRotateEnd = ControlPoint == Segment->Connections[1].ControlPoint ? false : bAutoRotateOnJoin;
	
		ULandscapeSplineControlPoint* Start = Segment->Connections[0].ControlPoint;
		ULandscapeSplineControlPoint* End = Segment->Connections[1].ControlPoint;

		ControlPoint->Location = Location;

		FVector StartLocation; FRotator StartRotation;
		Start->GetConnectionLocationAndRotation(Segment->Connections[0].SocketName, StartLocation, StartRotation);
		FVector EndLocation; FRotator EndRotation;
		End->GetConnectionLocationAndRotation(Segment->Connections[1].SocketName, EndLocation, EndRotation);

		// Set up tangent lengths
		Segment->Connections[0].TangentLen = static_cast<float>((EndLocation - StartLocation).Size());
		Segment->Connections[1].TangentLen = Segment->Connections[0].TangentLen;

		Segment->AutoFlipTangents();

		bool bUpdatedStart = false;
		bool bUpdatedEnd = false;
		if (bAutoRotateStart)
		{
			Start->AutoCalcRotation(bAlwaysRotateForward);
			Start->UpdateSplinePoints();
			bUpdatedStart = true;
		}

		if (bAutoRotateEnd)
		{
			End->AutoCalcRotation(bAlwaysRotateForward);
			End->UpdateSplinePoints();
			bUpdatedEnd = true;
		}

		// Control points' points are currently based on connected segments, so need to be updated.
		if (!bUpdatedStart && (Start->Mesh || Start == ControlPoint))
		{
			Start->UpdateSplinePoints();
			bUpdatedStart = true;
		}
		if (!bUpdatedEnd && (End->Mesh || End == ControlPoint))
		{
			End->UpdateSplinePoints();
			bUpdatedEnd = true;
		}

		// If we've called UpdateSplinePoints on either control point it will already have called UpdateSplinePoints on the new segment
		if (!(bUpdatedStart || bUpdatedEnd))
		{
			Segment->UpdateSplinePoints();
		}

		ULandscapeSplinesComponent* SplinesComponent = ControlPoint->GetOuterULandscapeSplinesComponent();
		SplinesComponent->MarkRenderStateDirty();

		// Adding a segment will change the linear navigation path, reset it
		SplineSelection->ResetNavigationPath();
		SplineSelection->SelectNavigationControlPoint(Start);

		return true;
	}

	void AddControlPoint(ULandscapeSplinesComponent* SplinesComponent, const FVector& LocalLocation)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_AddControlPoint", "Add Landscape Spline Control Point"));

		SplinesComponent->Modify();

		ULandscapeSplineControlPoint* NewControlPoint = NewObject<ULandscapeSplineControlPoint>(SplinesComponent, NAME_None, RF_Transactional);
		SplinesComponent->ControlPoints.Add(NewControlPoint);

		NewControlPoint->Location = LocalLocation;

		const TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		if (SelectedSplineControlPoints.Num() > 0)
		{
			ULandscapeSplineControlPoint* FirstPoint = *SelectedSplineControlPoints.CreateConstIterator();

			if (bDuplicatingControlPoint)
			{
				NewControlPoint->Rotation = FirstPoint->Rotation;
			}
			else
			{
				FVector NewSegmentDirection = (NewControlPoint->Location - FirstPoint->Location) * (FirstPoint->ConnectedSegments.Num() == 0 || FirstPoint->ConnectedSegments[0].End ? 1.0f : -1.0f);
				NewControlPoint->Rotation = NewSegmentDirection.Rotation();
			}

			NewControlPoint->Width       = FirstPoint->Width;
			NewControlPoint->LayerWidthRatio = FirstPoint->LayerWidthRatio;
			NewControlPoint->SideFalloff = FirstPoint->SideFalloff;
			NewControlPoint->LeftSideFalloffFactor = FirstPoint->LeftSideFalloffFactor;
			NewControlPoint->RightSideFalloffFactor = FirstPoint->RightSideFalloffFactor;
			NewControlPoint->LeftSideLayerFalloffFactor = FirstPoint->LeftSideLayerFalloffFactor;
			NewControlPoint->RightSideLayerFalloffFactor = FirstPoint->RightSideLayerFalloffFactor;
			NewControlPoint->EndFalloff  = FirstPoint->EndFalloff;

			if (bCopyMeshToNewControlPoint)
			{
				NewControlPoint->Mesh             = FirstPoint->Mesh;
				NewControlPoint->MeshScale        = FirstPoint->MeshScale;
				NewControlPoint->bPlaceSplineMeshesInStreamingLevels = FirstPoint->bPlaceSplineMeshesInStreamingLevels;
				NewControlPoint->BodyInstance = FirstPoint->BodyInstance;
				NewControlPoint->bCastShadow      = FirstPoint->bCastShadow;
			}

			for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
			{
				if (ControlPoint->ConnectedSegments.Num() == 0 || ControlPoint->ConnectedSegments[0].End)
				{
					AddSegment(ControlPoint, NewControlPoint, bAutoRotateOnJoin, !bDuplicatingControlPoint);
				}
				else
				{
					AddSegment(NewControlPoint, ControlPoint, !bDuplicatingControlPoint, bAutoRotateOnJoin);
				}
			}
		}
		else
		{
			// required to make control point visible
			NewControlPoint->UpdateSplinePoints();
		}

		SplineSelection->ResetNavigationPath();
		SplineSelection->SelectControlPoint(NewControlPoint, ESplineNavigationFlags::UpdatePropertiesWindows);

		EdMode->AutoUpdateDirtyLandscapeSplines();
		if (!SplinesComponent->IsRegistered())
		{
			SplinesComponent->RegisterComponent();
		}
		else
		{
			SplinesComponent->MarkRenderStateDirty();
		}
	}

	void DeleteSegment(ULandscapeSplineSegment* ToDelete, bool bInDeleteLooseEnds)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_DeleteSegment", "Delete Landscape Spline Segment"));

		ULandscapeSplinesComponent* SplinesComponent = ToDelete->GetOuterSafe();
		if (!SplinesComponent)
		{
			// Segment is already deleted
			return;
		}

		if (SplineSelection->IsSegmentSelected(ToDelete))
		{
			SplineSelection->DeSelectSegment(ToDelete, ESplineNavigationFlags::None);
		}

		SplinesComponent->Modify();

		ToDelete->Modify();
		ToDelete->DeleteSplinePoints();

		ToDelete->Connections[0].ControlPoint->Modify();
		ToDelete->Connections[1].ControlPoint->Modify();
		ToDelete->Connections[0].ControlPoint->ConnectedSegments.Remove(FLandscapeSplineConnection(ToDelete, 0));
		ToDelete->Connections[1].ControlPoint->ConnectedSegments.Remove(FLandscapeSplineConnection(ToDelete, 1));

		if (bInDeleteLooseEnds)
		{
			if (ToDelete->Connections[0].ControlPoint->ConnectedSegments.Num() == 0)
			{
				SplinesComponent->ControlPoints.Remove(ToDelete->Connections[0].ControlPoint);
			}
			if (ToDelete->Connections[1].ControlPoint != ToDelete->Connections[0].ControlPoint
				&& ToDelete->Connections[1].ControlPoint->ConnectedSegments.Num() == 0)
			{
				SplinesComponent->ControlPoints.Remove(ToDelete->Connections[1].ControlPoint);
			}
		}

		SplinesComponent->Segments.Remove(ToDelete);
		SplineSelection->ResetNavigationPath();

		ToDelete->Connections[0].ControlPoint->UpdateSplinePoints();
		ToDelete->Connections[1].ControlPoint->UpdateSplinePoints();

		EdMode->AutoUpdateDirtyLandscapeSplines();
		SplinesComponent->MarkRenderStateDirty();
	}

	void DeleteControlPoint(ULandscapeSplineControlPoint* ToDelete, bool bInDeleteLooseEnds)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_DeleteControlPoint", "Delete Landscape Spline Control Point"));

		ULandscapeSplinesComponent* SplinesComponent = ToDelete->GetOuterSafe();
		if (!SplinesComponent)
		{
			// Point is already deleted
			return;
		}

		// If needed, create prompt window before we start editing.  Creating the window can cause the selection code to touch the
		// spline network when it updates hit proxies.  Don't let that code observe an incomplete state.
		bool bConnectable = ToDelete->ConnectedSegments.Num() == 2 && ToDelete->ConnectedSegments[0].Segment != ToDelete->ConnectedSegments[1].Segment;
		int32 ConnectChoice = EAppReturnType::No;
		if (bConnectable)
		{
			ConnectChoice = FMessageDialog::Open(EAppMsgType::YesNoCancel, LOCTEXT("WantToJoinControlPoint", "Control point has two segments attached, do you want to join them?"));

			if (ConnectChoice == EAppReturnType::Cancel)
			{
				return;
			}
		}

		// Deselect before deletion: a subsequent modal dialog in the same loop can trigger
		// a reentrant GetWidgetRotation() call, which reads the first selected point and
		// would access a pending-kill object.
		if (SplineSelection->IsControlPointSelected(ToDelete))
		{
			SplineSelection->DeselectControlPoint(ToDelete, ESplineNavigationFlags::None);
		}

		SplinesComponent->Modify();
		ToDelete->Modify();
		ToDelete->DeleteSplinePoints();
		SplineSelection->ResetNavigationPath();

		if (bConnectable)
		{
			switch (ConnectChoice)
			{
			case EAppReturnType::Yes:
			{
				// Copy the other end of connection 1 into the near end of connection 0, then delete connection 1
				TArray<FLandscapeSplineConnection>& Connections = ToDelete->ConnectedSegments;
				Connections[0].Segment->Modify();
				Connections[1].Segment->Modify();

				Connections[0].GetNearConnection() = Connections[1].GetFarConnection();
				Connections[0].Segment->UpdateSplinePoints();

				Connections[1].Segment->DeleteSplinePoints();

				// Get the control point at the *other* end of the segment and remove it from it
				ULandscapeSplineControlPoint* OtherEnd = Connections[1].GetFarConnection().ControlPoint;
				OtherEnd->Modify();

				FLandscapeSplineConnection* OtherConnection = OtherEnd->ConnectedSegments.FindByKey(FLandscapeSplineConnection(Connections[1].Segment, 1 - Connections[1].End));
				*OtherConnection = FLandscapeSplineConnection(Connections[0].Segment, Connections[0].End);

				SplinesComponent->Segments.Remove(Connections[1].Segment);

				ToDelete->ConnectedSegments.Empty();

				SplinesComponent->ControlPoints.Remove(ToDelete);
				EdMode->AutoUpdateDirtyLandscapeSplines();
				SplinesComponent->MarkRenderStateDirty();

				return;
			}
			case EAppReturnType::No:
				// Use the "delete all segments" code below
				break;
			default:
				check(false); //unreachable
				break;
			}
		}

		for (FLandscapeSplineConnection& Connection : ToDelete->ConnectedSegments)
		{
			Connection.Segment->Modify();
			Connection.Segment->DeleteSplinePoints();

			// Get the control point at the *other* end of the segment and remove it from it
			// Note: ULandscapeSplineControlPoint::UpdateSplinePoints is called for this case, but not for the "Yes, joint segments" case
			// above.  It depends on the connected socket names only, not on the connected segment directions/values.
			ULandscapeSplineControlPoint* OtherEnd = Connection.GetFarConnection().ControlPoint;
			OtherEnd->Modify();
			OtherEnd->ConnectedSegments.Remove(FLandscapeSplineConnection(Connection.Segment, 1 - Connection.End));
			// OtherEnd might already be DeleteSplinePoints-ed when batch-deleting multiple points.
			if (OtherEnd->GetOuterSafe() != nullptr)
			{
				OtherEnd->UpdateSplinePoints();
			}

			SplinesComponent->Segments.Remove(Connection.Segment);

			if (bInDeleteLooseEnds)
			{
				if (OtherEnd != ToDelete
					&& OtherEnd->ConnectedSegments.Num() == 0)
				{
					SplinesComponent->ControlPoints.Remove(OtherEnd);
				}
			}
		}

		ToDelete->ConnectedSegments.Empty();

		SplinesComponent->ControlPoints.Remove(ToDelete);
		EdMode->AutoUpdateDirtyLandscapeSplines();
		SplinesComponent->MarkRenderStateDirty();
	}

	void SplitSegment(ULandscapeSplineSegment* Segment, const FVector& LocalLocation)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SplitSegment", "Split Landscape Spline Segment"));

		ULandscapeSplinesComponent* SplinesComponent = Segment->GetOuterULandscapeSplinesComponent();
		SplinesComponent->Modify();
		Segment->Modify();
		Segment->Connections[1].ControlPoint->Modify();

		float t;
		FVector Location;
		FVector Tangent;
		Segment->FindNearest(LocalLocation, t, Location, Tangent);

		if (bDuplicatingControlPoint)
		{
			DuplicateCacheSplitSegmentParam = t;
			DuplicateCacheSplitSegmentTangentLenStart = Segment->Connections[0].TangentLen;
			DuplicateCacheSplitSegmentTangentLenEnd = Segment->Connections[1].TangentLen;
			DuplicateCacheSplitSegmentTangentLen = static_cast<float>(Tangent.Size());
		}

		ULandscapeSplineControlPoint* NewControlPoint = NewObject<ULandscapeSplineControlPoint>(SplinesComponent, NAME_None, RF_Transactional);
		SplinesComponent->ControlPoints.Add(NewControlPoint);

		if (bDuplicatingControlPoint)
		{
			NewControlPoint->Location = LocalLocation;
			NewControlPoint->Rotation = DuplicateCachedRotation;
		}
		else
		{
			NewControlPoint->Location = Location;
			NewControlPoint->Rotation = Tangent.Rotation();
			NewControlPoint->Rotation.Roll = FMath::Lerp(Segment->Connections[0].ControlPoint->Rotation.Roll, Segment->Connections[1].ControlPoint->Rotation.Roll, t);
		}

		NewControlPoint->Width = FMath::Lerp(Segment->Connections[0].ControlPoint->Width, Segment->Connections[1].ControlPoint->Width, t);
		NewControlPoint->LayerWidthRatio = FMath::Lerp(Segment->Connections[0].ControlPoint->LayerWidthRatio, Segment->Connections[1].ControlPoint->LayerWidthRatio, t);
		NewControlPoint->SideFalloff = FMath::Lerp(Segment->Connections[0].ControlPoint->SideFalloff, Segment->Connections[1].ControlPoint->SideFalloff, t);
		NewControlPoint->EndFalloff = FMath::Lerp(Segment->Connections[0].ControlPoint->EndFalloff, Segment->Connections[1].ControlPoint->EndFalloff, t);
		NewControlPoint->LeftSideFalloffFactor = FMath::Clamp(FMath::Lerp(Segment->Connections[0].ControlPoint->LeftSideFalloffFactor, Segment->Connections[1].ControlPoint->LeftSideFalloffFactor, t), 0.f, 1.f);
		NewControlPoint->RightSideFalloffFactor = FMath::Clamp(FMath::Lerp(Segment->Connections[0].ControlPoint->RightSideFalloffFactor, Segment->Connections[1].ControlPoint->RightSideFalloffFactor, t), 0.f, 1.f);
		NewControlPoint->LeftSideLayerFalloffFactor = FMath::Clamp(FMath::Lerp(Segment->Connections[0].ControlPoint->LeftSideLayerFalloffFactor, Segment->Connections[1].ControlPoint->LeftSideLayerFalloffFactor, t), 0.f, 1.f);
		NewControlPoint->RightSideLayerFalloffFactor = FMath::Clamp(FMath::Lerp(Segment->Connections[0].ControlPoint->RightSideLayerFalloffFactor, Segment->Connections[1].ControlPoint->RightSideLayerFalloffFactor, t), 0.f, 1.f);

		ULandscapeSplineSegment* NewSegment = NewObject<ULandscapeSplineSegment>(SplinesComponent, NAME_None, RF_Transactional);
		SplinesComponent->Segments.Add(NewSegment);

		NewSegment->Connections[0].ControlPoint = NewControlPoint;
		NewSegment->Connections[0].TangentLen = static_cast<float>(Tangent.Size() * (1 - t));
		NewSegment->Connections[0].ControlPoint->ConnectedSegments.Add(FLandscapeSplineConnection(NewSegment, 0));
		NewSegment->Connections[1].ControlPoint = Segment->Connections[1].ControlPoint;
		NewSegment->Connections[1].TangentLen = Segment->Connections[1].TangentLen * (1 - t);
		NewSegment->Connections[1].ControlPoint->ConnectedSegments.Add(FLandscapeSplineConnection(NewSegment, 1));
		NewSegment->LayerName = Segment->LayerName;
		NewSegment->SplineMeshes = Segment->SplineMeshes;
		NewSegment->LDMaxDrawDistance = Segment->LDMaxDrawDistance;
		NewSegment->bRaiseTerrain = Segment->bRaiseTerrain;
		NewSegment->bLowerTerrain = Segment->bLowerTerrain;
		NewSegment->BodyInstance = Segment->BodyInstance;
		NewSegment->bCastShadow = Segment->bCastShadow;
		NewSegment->TranslucencySortPriority = Segment->TranslucencySortPriority;
		NewSegment->RuntimeVirtualTextures = Segment->RuntimeVirtualTextures;
		NewSegment->VirtualTextureLodBias = Segment->VirtualTextureLodBias;
		NewSegment->VirtualTextureCullMips = Segment->VirtualTextureCullMips;
		NewSegment->VirtualTextureRenderPassType = Segment->VirtualTextureRenderPassType;
		NewSegment->bRenderCustomDepth = Segment->bRenderCustomDepth;
		NewSegment->CustomDepthStencilWriteMask = Segment->CustomDepthStencilWriteMask;
		NewSegment->CustomDepthStencilValue = Segment->CustomDepthStencilValue;

		Segment->Connections[0].TangentLen *= t;
		Segment->Connections[1].ControlPoint->ConnectedSegments.Remove(FLandscapeSplineConnection(Segment, 1));
		Segment->Connections[1].ControlPoint = NewControlPoint;
		Segment->Connections[1].TangentLen = static_cast<float>(-Tangent.Size() * t);
		Segment->Connections[1].ControlPoint->ConnectedSegments.Add(FLandscapeSplineConnection(Segment, 1));

		Segment->UpdateSplinePoints();
		NewSegment->UpdateSplinePoints();

		SplineSelection->ClearSelection();

		SplinesComponent->MarkRenderStateDirty();
		SplinesComponent->CheckSplinesValid();
	}

	bool UpdateSplitSegment(ULandscapeSplineControlPoint* ControlPoint, const FVector& LocalLocation)
	{
		check(ControlPoint->ConnectedSegments.Num() == 2);
		ULandscapeSplineSegment* Segment0 = ControlPoint->ConnectedSegments[0].Segment;
		ULandscapeSplineSegment* Segment1 = ControlPoint->ConnectedSegments[1].Segment;
		ULandscapeSplineSegment *Segment, *NewSegment;
		if (ControlPoint->ConnectedSegments[0].End == 0)
		{
			Segment = ControlPoint->ConnectedSegments[1].Segment;
			NewSegment = ControlPoint->ConnectedSegments[0].Segment;
		}
		else
		{
			Segment = ControlPoint->ConnectedSegments[0].Segment;
			NewSegment = ControlPoint->ConnectedSegments[1].Segment;
		}

		float t, t0, t1, tseg;
		FVector Location0, Location1;
		FVector Tangent0, Tangent1;
		Segment->FindNearest(LocalLocation, t0, Location0, Tangent0);
		NewSegment->FindNearest(LocalLocation, t1, Location1, Tangent1);

		ULandscapeSplineSegment* UseSegment;
		if (FVector::Distance(LocalLocation, Location0) < FVector::Distance(LocalLocation, Location1))
		{
			t = DuplicateCacheSplitSegmentParam * t0;
			tseg = t0;
			UseSegment = Segment;
		}
		else
		{
			t = DuplicateCacheSplitSegmentParam + (1 - DuplicateCacheSplitSegmentParam) * t1;
			tseg = t1;
			UseSegment = NewSegment;
		}
		DuplicateCacheSplitSegmentParam = t;

		ControlPoint->Location = LocalLocation;

		// Do not update rotation during alt-drag.
		//ControlPoint->Rotation.Roll = FMath::Lerp(UseSegment->Connections[0].ControlPoint->Rotation.Roll, UseSegment->Connections[1].ControlPoint->Rotation.Roll, tseg);
		ControlPoint->Width = FMath::Lerp(UseSegment->Connections[0].ControlPoint->Width, UseSegment->Connections[1].ControlPoint->Width, tseg);
		ControlPoint->LayerWidthRatio = FMath::Lerp(UseSegment->Connections[0].ControlPoint->LayerWidthRatio, UseSegment->Connections[1].ControlPoint->LayerWidthRatio, tseg);
		ControlPoint->SideFalloff = FMath::Lerp(UseSegment->Connections[0].ControlPoint->SideFalloff, UseSegment->Connections[1].ControlPoint->SideFalloff, tseg);
		ControlPoint->LeftSideFalloffFactor = FMath::Clamp(FMath::Lerp(UseSegment->Connections[0].ControlPoint->LeftSideFalloffFactor, UseSegment->Connections[1].ControlPoint->LeftSideFalloffFactor, tseg), 0.f, 1.f);
		ControlPoint->RightSideFalloffFactor = FMath::Clamp(FMath::Lerp(UseSegment->Connections[0].ControlPoint->RightSideFalloffFactor, UseSegment->Connections[1].ControlPoint->RightSideFalloffFactor, tseg), 0.f, 1.f);
		ControlPoint->LeftSideLayerFalloffFactor = FMath::Clamp(FMath::Lerp(UseSegment->Connections[0].ControlPoint->LeftSideLayerFalloffFactor, UseSegment->Connections[1].ControlPoint->LeftSideLayerFalloffFactor, tseg), 0.f, 1.f);
		ControlPoint->RightSideLayerFalloffFactor = FMath::Clamp(FMath::Lerp(UseSegment->Connections[0].ControlPoint->RightSideLayerFalloffFactor, UseSegment->Connections[1].ControlPoint->RightSideLayerFalloffFactor, tseg), 0.f, 1.f);
		ControlPoint->EndFalloff = FMath::Lerp(UseSegment->Connections[0].ControlPoint->EndFalloff, UseSegment->Connections[1].ControlPoint->EndFalloff, tseg);

		Segment->Connections[0].TangentLen = DuplicateCacheSplitSegmentTangentLenStart * t;
		Segment->Connections[1].TangentLen = -DuplicateCacheSplitSegmentTangentLen * t;

		NewSegment->Connections[0].TangentLen = DuplicateCacheSplitSegmentTangentLen * (1 - t);
		NewSegment->Connections[1].TangentLen = DuplicateCacheSplitSegmentTangentLenEnd * (1 - t);

		if (bAutoChangeConnectionsOnMove)
		{
			ControlPoint->AutoSetConnections(/*bIncludingValid =*/true);
		}

		ControlPoint->UpdateSplinePoints();
		Segment->UpdateSplinePoints();
		NewSegment->UpdateSplinePoints();

		ULandscapeSplinesComponent* SplinesComponent = ControlPoint->GetOuterULandscapeSplinesComponent();
		SplinesComponent->MarkRenderStateDirty();
		SplinesComponent->CheckSplinesValid();

		return true;
	}

	static void FlipSegment(ULandscapeSplineSegment* Segment)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_FlipSegment", "Flip Landscape Spline Segment"));

		ULandscapeSplinesComponent* SplinesComponent = Segment->GetOuterULandscapeSplinesComponent();
		SplinesComponent->Modify();
		Segment->Modify();

		Segment->Connections[0].ControlPoint->Modify();
		Segment->Connections[1].ControlPoint->Modify();
		Segment->Connections[0].ControlPoint->ConnectedSegments.FindByKey(FLandscapeSplineConnection(Segment, 0))->End = 1;
		Segment->Connections[1].ControlPoint->ConnectedSegments.FindByKey(FLandscapeSplineConnection(Segment, 1))->End = 0;
		Swap(Segment->Connections[0], Segment->Connections[1]);

		Segment->UpdateSplinePoints();
	}

	static void SnapControlPointToGround(ULandscapeSplineControlPoint* ControlPoint)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SnapToGround", "Snap Landscape Spline to Ground"));

		ULandscapeSplinesComponent* SplinesComponent = ControlPoint->GetOuterULandscapeSplinesComponent();
		SplinesComponent->Modify();
		ControlPoint->Modify();

		const FTransform LocalToWorld = SplinesComponent->GetComponentToWorld();
		const FVector Start = LocalToWorld.TransformPosition(ControlPoint->Location);
		const FVector End = Start + FVector(0, 0, -HALF_WORLD_MAX);

		static FName TraceTag = FName(TEXT("SnapLandscapeSplineControlPointToGround"));
		FHitResult Hit;
		UWorld* World = SplinesComponent->GetWorld();
		check(World);
		if (World->LineTraceSingleByObjectType(Hit, Start, End, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(NAME_None, FCollisionQueryParams::GetUnknownStatId(),true)))
		{
			ControlPoint->Location = LocalToWorld.InverseTransformPosition(Hit.Location);
			ControlPoint->UpdateSplinePoints();
			SplinesComponent->MarkRenderStateDirty();
		}
	}

	void UpdateSplineMeshLevels()
	{
		for (ULandscapeSplineControlPoint* ControlPoint : SplineSelection->GetSelectedSplineControlPoints())
		{
			const bool bUpdateCollision = true;
			const bool bUpdateSegments = false;
			const bool bUpdateMeshLevel = true;
			ControlPoint->UpdateSplinePoints(bUpdateCollision, bUpdateSegments, bUpdateMeshLevel);
		}

		for (ULandscapeSplineSegment* Segment : SplineSelection->GetSelectedSplineSegments())
		{
			const bool bUpdateCollision = true;
			const bool bUpdateMeshLevel = true;
			Segment->UpdateSplinePoints(bUpdateCollision, bUpdateMeshLevel);
		}
	}

	bool CanMoveSelectedToLevel() const
	{
		// Move to level only supportd on LandscapeProxy Splines
		for (ULandscapeSplineControlPoint* ControlPoint : SplineSelection->GetSelectedSplineControlPoints())
		{
			ULandscapeSplinesComponent* LandscapeSplinesComp = ControlPoint->GetOuterULandscapeSplinesComponent();
			ALandscapeProxy* FromProxy = LandscapeSplinesComp ? Cast<ALandscapeProxy>(LandscapeSplinesComp->GetOuter()) : nullptr;
			if (!FromProxy)
			{
				return false;
			}
		}

		return true;
	}

	void MoveSelectedToLevel()
	{
		TSet<ALandscapeProxy*> FromProxies;
		ALandscapeProxy* ToLandscape = nullptr;

		for (ULandscapeSplineControlPoint* ControlPoint : SplineSelection->GetSelectedSplineControlPoints())
		{
			ULandscapeSplinesComponent* LandscapeSplinesComp = ControlPoint->GetOuterULandscapeSplinesComponent();
			ALandscapeProxy* FromProxy = LandscapeSplinesComp ? Cast<ALandscapeProxy>(LandscapeSplinesComp->GetOuter()) : nullptr;
			if (FromProxy)
			{
				ULandscapeInfo* ProxyLandscapeInfo = FromProxy->GetLandscapeInfo();
				check(ProxyLandscapeInfo);
				if (!ToLandscape)
				{
					ToLandscape = ProxyLandscapeInfo->GetCurrentLevelLandscapeProxy(/*bRegistered =*/true);
					if (!ToLandscape)
					{
						// No Landscape Proxy, don't support for creating only for Spline now
						return;
					}
				}

				ProxyLandscapeInfo->MoveSplineToLevel(ControlPoint, ToLandscape->GetLevel());
			}
		}
				
		ULandscapeSplinesComponent* SplineComponent = ToLandscape ? ToLandscape->GetSplinesComponent() : nullptr;
		if (SplineComponent)
		{
			if (!SplineComponent->IsRegistered())
			{
				SplineComponent->RegisterComponent();
			}
			else
			{
				SplineComponent->MarkRenderStateDirty();
			}
			SplineComponent->CheckSplinesValid();
		}

		GUnrealEd->RedrawLevelEditingViewports();
	}

	void ShowSplineProperties()
	{
		TArray<UObject*> Objects;
		Objects.Reset(SplineSelection->GetSelectedSplineControlPoints().Num() + SplineSelection->GetSelectedSplineSegments().Num());
		Algo::Copy(SplineSelection->GetSelectedSplineControlPoints(), Objects);
		Algo::Copy(SplineSelection->GetSelectedSplineSegments(), Objects);

		FPropertyEditorModule& PropertyModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		if (!PropertyModule.HasUnlockedDetailViews())
		{
			PropertyModule.CreateFloatingDetailsView(Objects, true);
		}
		else
		{
			PropertyModule.UpdatePropertyViews(Objects);
		}
	}

	/** Existing spline owner to add a new control point to: the owner of the selection, else the clicked spline owner if it can be edited */
	ILandscapeSplineInterface* FindSplineOwnerForNewControlPoint(AActor* ClickedActor) const
	{
		// If we have a selection use the landscape of the selected spline
		const TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();
		if (SelectedSplineControlPoints.Num() > 0)
		{
			ULandscapeSplinesComponent* SelectedSplinesComponent = SelectedSplineControlPoints[0]->GetOuterULandscapeSplinesComponent();
			if (ILandscapeSplineInterface* SelectedSplineOwner = SelectedSplinesComponent ? SelectedSplinesComponent->GetSplineOwner() : nullptr)
			{
				return SelectedSplineOwner;
			}
		}

		// Here we want to make sure we are selecting the valid type (Grid based or not)
		ILandscapeSplineInterface* ClickedSplineOwner = nullptr;
		if (EdMode->IsGridBased())
		{
			ClickedSplineOwner = Cast<ALandscapeSplineActor>(ClickedActor);
		}
		else
		{
			ClickedSplineOwner = Cast<ALandscapeProxy>(ClickedActor);
		}

		// Spline owners of every landscape are hit-testable, including ones inside a Level Instance that isn't being edited. Adding a control
		// point doesn't retarget and the hit location is local to the target, so the clicked owner must belong to the target
		return ClickedSplineOwner && CanEditTargetSplineOwner(ClickedActor) ? ClickedSplineOwner : nullptr;
	}

	virtual bool BeginTool(FEditorViewportClient* ViewportClient, const FLandscapeToolTarget& InTarget, const FVector& InHitLocation) override
	{
		HHitProxy* HitProxy = ViewportClient->Viewport->GetHitProxy(ViewportClient->Viewport->GetMouseX(), ViewportClient->Viewport->GetMouseY());
		if (HitProxy && ViewportClient->IsCtrlPressed())
		{
			LandscapeInfo = InTarget.LandscapeInfo.Get();
			const HActor* ActorProxy = HitProxyCast<HActor>(HitProxy);
			ILandscapeSplineInterface* SplineOwner = FindSplineOwnerForNewControlPoint(ActorProxy ? ActorProxy->Actor.Get() : nullptr);
			const bool bIsGridBased = EdMode->IsGridBased();

			// Open transaction here because we might be creating an actor or later a spline component
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_AddControlPoint", "Add Landscape Spline Control Point"));
			if (!SplineOwner)
			{
				if (bIsGridBased)
				{
					// Create Spline Actor at World Position (InHitLocation is local to Landscape)
					FVector WorldHitLocation = LandscapeInfo->LandscapeActor.Get()->LandscapeActorToWorld().TransformPosition(InHitLocation);
					SplineOwner = LandscapeInfo->CreateSplineActor(WorldHitLocation);
				}
				else
				{
					// Default to Current level Landscape
					SplineOwner = LandscapeInfo->GetCurrentLevelLandscapeProxy(/*bRegistered =*/true);
				}
			}

			// No Spline Owner found
			if (!SplineOwner || !SplineOwner->IsSplineOwnerValid())
			{
				return false;
			}

			ULandscapeSplinesComponent* SplinesComponent = SplineOwner->GetSplinesComponent();
			if (!SplinesComponent)
			{
				SplineOwner->CreateSplineComponent();
				SplinesComponent = SplineOwner->GetSplinesComponent();
				check(SplinesComponent);
			}

			// Get Main Landscape Actor to Spline Component Transform
			const FTransform LandscapeToSpline = SplineOwner->LandscapeActorToWorld().GetRelativeTransform(SplinesComponent->GetComponentTransform());

			// Local to SplineComponent
			AddControlPoint(SplinesComponent, LandscapeToSpline.TransformPosition(InHitLocation));

			GUnrealEd->RedrawLevelEditingViewports();

			return true;
		}

		return false;
	}

	virtual void EndTool(FEditorViewportClient* ViewportClient) override
	{
		LandscapeInfo = nullptr;
	}

	virtual bool MouseMove(FEditorViewportClient* ViewportClient, FViewport* Viewport, int32 x, int32 y) override
	{
		return true;
	}

	/** Landscape owning a spline control point or segment, or null if it has none */
	static ULandscapeInfo* GetSplineElementLandscapeInfo(const UObject* SplineElement)
	{
		const AActor* SplineOwnerActor = SplineElement ? SplineElement->GetTypedOuter<AActor>() : nullptr;
		const ILandscapeSplineInterface* SplineOwner = Cast<ILandscapeSplineInterface>(SplineOwnerActor);
		return SplineOwner ? SplineOwner->GetLandscapeInfo() : nullptr;
	}

	/** Whether the splines of a spline owner actor can be edited: it isn't in a Level Instance that isn't being edited, and its landscape can be targeted */
	bool CanEditSplineOwner(const AActor* SplineOwnerActor) const
	{
		const ILandscapeSplineInterface* SplineOwner = Cast<ILandscapeSplineInterface>(SplineOwnerActor);
		if (!SplineOwner)
		{
			return false;
		}

		// The tool creates spline actors in their landscape's level, but they can be moved elsewhere (e.g. into a Level Instance created from a
		// selection) and still belong to the landscape through its GUID, so their landscape being targetable isn't enough
		if (SplineOwnerActor->IsInLevelInstance() && !SplineOwnerActor->IsInEditLevelInstance())
		{
			return false;
		}

		return EdMode->CanTargetLandscape(SplineOwner->GetLandscapeInfo());
	}

	/** Whether the splines of a spline owner actor can be edited (see CanEditSplineOwner) and belong to the target landscape */
	bool CanEditTargetSplineOwner(const AActor* SplineOwnerActor) const
	{
		const ILandscapeSplineInterface* SplineOwner = Cast<ILandscapeSplineInterface>(SplineOwnerActor);
		return SplineOwner && SplineOwner->GetLandscapeInfo() == EdMode->CurrentToolTarget.LandscapeInfo.Get() && CanEditSplineOwner(SplineOwnerActor);
	}

	/**
	 * Spline control point or segment under a hit proxy, or null if the hit proxy isn't part of a spline or its spline owner can't be
	 * edited (see CanEditSplineOwner). Splines of every landscape are rendered and hit-testable, including ones inside a
	 * Level Instance that isn't being edited, so clicked elements must always be resolved through this.
	 */
	UObject* GetEditableSplineElementFromHitProxy(HHitProxy* HitProxy) const
	{
		UObject* SplineElement = nullptr;
		if (HLandscapeSplineProxy_ControlPoint* ControlPointProxy = HitProxyCast<HLandscapeSplineProxy_ControlPoint>(HitProxy))
		{
			SplineElement = ControlPointProxy->ControlPoint;
		}
		else if (HLandscapeSplineProxy_Segment* SegmentProxy = HitProxyCast<HLandscapeSplineProxy_Segment>(HitProxy))
		{
			SplineElement = SegmentProxy->SplineSegment;
		}
		else if (HActor* ActorProxy = HitProxyCast<HActor>(HitProxy))
		{
			// Spline meshes
			const UMeshComponent* MeshComponent = Cast<UMeshComponent>(ActorProxy->PrimComponent);
			ULandscapeSplinesComponent* SplinesComponent = MeshComponent && ActorProxy->Actor ? ActorProxy->Actor->FindComponentByClass<ULandscapeSplinesComponent>() : nullptr;
			SplineElement = SplinesComponent ? SplinesComponent->GetOwnerForMeshComponent(MeshComponent) : nullptr;
		}

		return SplineElement && CanEditSplineOwner(SplineElement->GetTypedOuter<AActor>()) ? SplineElement : nullptr;
	}

	bool HasSplineSelection() const
	{
		return SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0;
	}

	/** Selected control points plus the control points at both ends of selected segments (may contain duplicates) */
	TArray<ULandscapeSplineControlPoint*> GetSelectionControlPoints() const
	{
		TArray<ULandscapeSplineControlPoint*> ControlPoints = SplineSelection->GetSelectedSplineControlPoints();
		for (const ULandscapeSplineSegment* Segment : SplineSelection->GetSelectedSplineSegments())
		{
			ControlPoints.Add(Segment->Connections[0].ControlPoint);
			ControlPoints.Add(Segment->Connections[1].ControlPoint);
		}
		return ControlPoints;
	}

	/**
	 * Targets the landscape of a spline element, if it can be targeted. Returns true if the target changed, in which case a selection must be
	 * replaced rather than added to, so that it only contains elements of the target
	 */
	bool RetargetToSplineElementLandscape(const UObject* SplineElement)
	{
		ULandscapeInfo* SplineElementLandscapeInfo = GetSplineElementLandscapeInfo(SplineElement);
		if (SplineElementLandscapeInfo == EdMode->CurrentToolTarget.LandscapeInfo.Get() || !EdMode->CanTargetLandscape(SplineElementLandscapeInfo))
		{
			return false;
		}

		EdMode->SetTargetLandscape(SplineElementLandscapeInfo);
		return true;
	}

	/** Selects a clicked control point, or deselects it on shift-click if it's already selected */
	void SelectClickedControlPoint(ULandscapeSplineControlPoint* ControlPoint, bool bIsShiftDown)
	{
		if (bIsShiftDown && ControlPoint->IsSplineSelected())
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_DeselectPoint", "Deselect Landscape Spline Point"));
			SplineSelection->DeselectControlPoint(ControlPoint, ESplineNavigationFlags::UpdatePropertiesWindows);
			GEditor->SelectNone(/*bNoteSelectionChange =*/true, /*bDeselectBSPSurfs =*/true);
		}
		else
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectPoint", "Select Landscape Spline Point"));
			const bool bRetargeted = RetargetToSplineElementLandscape(ControlPoint);
			const bool bAddToSelection = bIsShiftDown && !bRetargeted;
			SplineSelection->SelectControlPoint(ControlPoint, ESplineNavigationFlags::UpdatePropertiesWindows | (bAddToSelection ? ESplineNavigationFlags::AddToSelection : ESplineNavigationFlags::None));
			GEditor->SelectNone(/*bNoteSelectionChange =*/true, /*bDeselectBSPSurfs =*/true);
		}
	}

	/** Selects a clicked segment, or deselects it on shift-click if it's already selected */
	void SelectClickedSegment(ULandscapeSplineSegment* Segment, bool bIsShiftDown)
	{
		if (bIsShiftDown && Segment->IsSplineSelected())
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_DeselectSegment", "Deselect Landscape Spline Segment"));
			SplineSelection->DeSelectSegment(Segment, ESplineNavigationFlags::UpdatePropertiesWindows);
			GEditor->SelectNone(/*bNoteSelectionChange =*/true, /*bDeselectBSPSurfs =*/true);
		}
		else
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectSegment", "Select Landscape Spline Segment"));
			const bool bRetargeted = RetargetToSplineElementLandscape(Segment);
			const bool bAddToSelection = bIsShiftDown && !bRetargeted;
			SplineSelection->SelectSegment(Segment, ESplineNavigationFlags::UpdatePropertiesWindows | (bAddToSelection ? ESplineNavigationFlags::AddToSelection : ESplineNavigationFlags::None));
			GEditor->SelectNone(/*bNoteSelectionChange =*/true, /*bDeselectBSPSurfs =*/true);
		}
	}

	/**
	 * Connects the selected control points to a clicked control point. If a single control point from another spline actor is selected,
	 * the clicked spline is merged into that actor instead. Returns false if no control point was clicked.
	 */
	bool ConnectSelectionToClickedControlPoint(ULandscapeSplineControlPoint* ClickedControlPoint)
	{
		if (!ClickedControlPoint)
		{
			return false;
		}

		const TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();
		if (SelectedSplineControlPoints.Num() == 1 && MergeSplineActors(SelectedSplineControlPoints[0], ClickedControlPoint))
		{
			return true;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_AddSegment", "Add Landscape Spline Segment"));
		for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
		{
			AddSegment(ControlPoint, ClickedControlPoint, bAutoRotateOnJoin, bAutoRotateOnJoin);
		}

		EdMode->AutoUpdateDirtyLandscapeSplines();
		GUnrealEd->RedrawLevelEditingViewports();

		return true;
	}

	/**
	 * Moves the spline of ClickedControlPoint into the spline actor owning SourceControlPoint and connects the two control points.
	 * Returns false if they aren't owned by two different spline actors, in which case nothing is done.
	 */
	bool MergeSplineActors(ULandscapeSplineControlPoint* SourceControlPoint, ULandscapeSplineControlPoint* ClickedControlPoint)
	{
		ULandscapeSplinesComponent* SourceComponent = SourceControlPoint->GetOuterULandscapeSplinesComponent();
		ALandscapeSplineActor* SourceSplineActor = SourceComponent ? Cast<ALandscapeSplineActor>(SourceComponent->GetOuter()) : nullptr;

		ULandscapeSplinesComponent* ClickedComponent = ClickedControlPoint->GetOuterULandscapeSplinesComponent();
		ALandscapeSplineActor* ClickedSplineActor = ClickedComponent ? Cast<ALandscapeSplineActor>(ClickedComponent->GetOuter()) : nullptr;

		if (!SourceSplineActor || !ClickedSplineActor || SourceSplineActor == ClickedSplineActor)
		{
			return false;
		}

		if (SourceSplineActor->GetLandscapeGuid() != ClickedSplineActor->GetLandscapeGuid())
		{
			UE_LOGF(LogLandscapeEdMode, Warning, "Can't merge LandscapeSplineActors belonging to different Landscapes");
			return true;
		}

		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_MergeSpline", "Merge Spline"));

			ULandscapeInfo* SourceLandscapeInfo = SourceSplineActor->GetLandscapeInfo();
			check(SourceLandscapeInfo);

			SourceLandscapeInfo->MoveSpline(ClickedControlPoint, SourceSplineActor);
			AddSegment(SourceControlPoint, ClickedControlPoint, /*bAutoRotateStart =*/true, /*bAutoRotateEnd =*/true);

			// Moving the spline should leave us with an empty actor that we can delete
			if (ClickedComponent->GetControlPoints().Num() == 0)
			{
				ClickedSplineActor->GetWorld()->EditorDestroyActor(ClickedSplineActor, /*bShouldModifyLevel =*/true);
			}
		}
		SourceComponent->CheckSplinesValid();

		return true;
	}

	/** Splits a clicked segment at the landscape location under the cursor. Returns false if no segment of the target landscape was clicked */
	bool SplitClickedSegment(ULandscapeSplineSegment* ClickedSegment, FEditorViewportClient* ViewportClient)
	{
		// Splitting doesn't retarget and the hit location is local to the target, so the segment must belong to the target
		if (!ClickedSegment || !CanEditTargetSplineOwner(ClickedSegment->GetTypedOuter<AActor>()))
		{
			return false;
		}

		ULandscapeSplinesComponent* SplinesComponent = ClickedSegment->GetOuterULandscapeSplinesComponent();
		ILandscapeSplineInterface* SplineOwner = SplinesComponent->GetSplineOwner();
		if (!SplineOwner || !SplineOwner->IsSplineOwnerValid())
		{
			return false;
		}

		FVector HitLocation;
		if (EdMode->LandscapeMouseTrace(ViewportClient, HitLocation))
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SplitSegment", "Split Landscape Spline Segment"));

			const FTransform LandscapeToSpline = SplineOwner->LandscapeActorToWorld().GetRelativeTransform(SplinesComponent->GetComponentTransform());
			SplitSegment(ClickedSegment, LandscapeToSpline.TransformPosition(HitLocation));

			GUnrealEd->RedrawLevelEditingViewports();
		}

		return true;
	}

	/** Starts dragging a tangent handle. Handles are only drawn for selected elements, so their segment is always editable. */
	void BeginTangentDrag(ULandscapeSplineSegment* Segment, bool bEnd, FEditorViewportClient* ViewportClient)
	{
		DraggingTangent_Segment = Segment;
		DraggingTangent_End = bEnd;
		DraggingTangent_Length = DraggingTangent_Segment->Connections[DraggingTangent_End].TangentLen;

		// Coord system MUST be set here, even if widget coord system space claims to already be in local space.
		DraggingTangent_CacheCoordSpace = ViewportClient->GetWidgetCoordSystemSpace();
		ViewportClient->SetWidgetCoordSystemSpace(ECoordSystem::COORD_Local);
		ViewportClient->SetRequiredCursorOverride(/*WantOverride =*/true, EMouseCursor::GrabHandClosed);

		GEditor->BeginTransaction(LOCTEXT("LandscapeSpline_ModifyTangent", "Modify Landscape Spline Tangent"));
		ULandscapeSplinesComponent* SplinesComponent = DraggingTangent_Segment->GetOuterULandscapeSplinesComponent();
		SplinesComponent->Modify();
		DraggingTangent_Segment->Modify();
	}

	void EndTangentDrag(FEditorViewportClient* ViewportClient)
	{
		DraggingTangent_Segment->UpdateSplinePoints(/*bUpdateCollision =*/true);

		DraggingTangent_Segment = nullptr;

		ViewportClient->SetWidgetCoordSystemSpace(DraggingTangent_CacheCoordSpace);
		ViewportClient->SetRequiredCursorOverride(/*WantOverride =*/false);

		EdMode->AutoUpdateDirtyLandscapeSplines();
		GEditor->EndTransaction();
	}

	bool ShowSelectionProperties()
	{
		if (!HasSplineSelection())
		{
			return false;
		}

		ShowSplineProperties();
		return true;
	}

	bool AutoRotateSelection()
	{
		const TArray<ULandscapeSplineControlPoint*> ControlPoints = GetSelectionControlPoints();
		if (ControlPoints.IsEmpty())
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_AutoRotate", "Auto-rotate Landscape Spline Control Points"));
		for (ULandscapeSplineControlPoint* ControlPoint : ControlPoints)
		{
			ControlPoint->AutoCalcRotation(bAlwaysRotateForward);
			ControlPoint->UpdateSplinePoints();
		}

		EdMode->AutoUpdateDirtyLandscapeSplines();
		return true;
	}

	bool FlipSelection()
	{
		if (SplineSelection->GetSelectedSplineSegments().Num() == 0)
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_FlipSegments", "Flip Selected Landscape Spline Segments"));
		FlipSelectedSplineSegments();
		return true;
	}

	bool AutoFlipSelectionTangents()
	{
		const TArray<ULandscapeSplineControlPoint*> ControlPoints = GetSelectionControlPoints();
		if (ControlPoints.IsEmpty())
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_AutoFlipTangents", "Auto-flip Landscape Spline Tangents"));
		for (ULandscapeSplineControlPoint* ControlPoint : ControlPoints)
		{
			ControlPoint->AutoFlipTangents();
			ControlPoint->UpdateSplinePoints();
		}

		EdMode->AutoUpdateDirtyLandscapeSplines();
		return true;
	}

	bool SnapSelectionToGround()
	{
		const TArray<ULandscapeSplineControlPoint*> ControlPoints = GetSelectionControlPoints();
		if (ControlPoints.IsEmpty())
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SnapToGround", "Snap Landscape Spline to Ground"));
		for (ULandscapeSplineControlPoint* ControlPoint : ControlPoints)
		{
			SnapControlPointToGround(ControlPoint);
		}

		SplineSelection->UpdatePropertiesWindows();
		EdMode->AutoUpdateDirtyLandscapeSplines();
		return true;
	}

	bool SelectConnectedToSelection()
	{
		if (!HasSplineSelection())
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectConnectedSegments", "Select Landscape Spline Connected Segments"));
		SplineSelection->SelectConnected();
		SplineSelection->UpdatePropertiesWindows();
		return true;
	}

	virtual bool HandleClick(HHitProxy* HitProxy, const FViewportClick& Click) override
	{
		// Handled in InputKey
		if (HitProxyCast<HWidgetAxis>(HitProxy) || HitProxyCast<HLandscapeSplineProxy_Tangent>(HitProxy))
		{
			return false;
		}

		UObject* ClickedSplineElement = GetEditableSplineElementFromHitProxy(HitProxy);
		if (ULandscapeSplineControlPoint* ClickedControlPoint = Cast<ULandscapeSplineControlPoint>(ClickedSplineElement))
		{
			SelectClickedControlPoint(ClickedControlPoint, Click.IsShiftDown());
			return true;
		}

		if (ULandscapeSplineSegment* ClickedSegment = Cast<ULandscapeSplineSegment>(ClickedSplineElement))
		{
			SelectClickedSegment(ClickedSegment, Click.IsShiftDown());
			return true;
		}

		if (HasSplineSelection())
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_ClearSelection", "Clear Landscape Spline Selection"));
			SplineSelection->ClearSelection();
		}
		return false;
	}

	virtual bool InputKey(FEditorViewportClient* InViewportClient, FViewport* InViewport, FKey InKey, EInputEvent InEvent) override
	{
		if (InEvent == IE_Pressed)
		{
			if ((InKey == EKeys::F4 && ShowSelectionProperties())
				|| (InKey == EKeys::R && AutoRotateSelection())
				|| (InKey == EKeys::F && FlipSelection())
				|| (InKey == EKeys::T && AutoFlipSelectionTangents())
				|| (InKey == EKeys::End && SnapSelectionToGround())
				|| (InKey == EKeys::A && IsCtrlDown(InViewport) && SelectConnectedToSelection()))
			{
				return true;
			}

			if (InKey == EKeys::LeftMouseButton)
			{
				HHitProxy* HitProxy = InViewport->GetHitProxy(InViewport->GetMouseX(), InViewport->GetMouseY());

				if (IsCtrlDown(InViewport))
				{
					UObject* ClickedSplineElement = GetEditableSplineElementFromHitProxy(HitProxy);

					if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0)
					{
						if (ConnectSelectionToClickedControlPoint(Cast<ULandscapeSplineControlPoint>(ClickedSplineElement)))
						{
							return true;
						}
					}
					else if (SplitClickedSegment(Cast<ULandscapeSplineSegment>(ClickedSplineElement), InViewportClient))
					{
						return true;
					}
				}

				if (HitProxyCast<HWidgetAxis>(HitProxy))
				{
					// BeginTransform isn't called for Legacy gizmos, so we call it here for a common codepath with new gizmos
					const bool bIsDuplicatingControlPoints = InViewportClient->IsAltPressed();
					BeginTransformInternal(FGizmoState(), bIsDuplicatingControlPoints);

					return false; // We're not actually handling this case ourselves, just wrapping it in a transaction
				}

				if (const HLandscapeSplineProxy_Tangent* TangentProxy = HitProxyCast<HLandscapeSplineProxy_Tangent>(HitProxy))
				{
					BeginTangentDrag(TangentProxy->SplineSegment, TangentProxy->End, InViewportClient);

					return false; // false to let FEditorViewportClient.InputKey start mouse tracking and enable InputDelta() so we can use it
				}
			}
		}
		else if (InEvent == IE_Released)
		{
			if (InKey == EKeys::LeftMouseButton)
			{
				if (bMovingControlPoint)
				{
					EndTransform(FGizmoState());
				}
				else if (DraggingTangent_Segment)
				{
					EndTangentDrag(InViewportClient); // Returning false lets FEditorViewportClient.InputKey end mouse tracking
				}
			}

			// To avoid updating while Ctrl+LMB / Ctrl+RMB+LMB, handle the case one button(s) are released
			if (InKey == EKeys::RightMouseButton && IsCtrlDown(InViewport) && SplineSelection->GetSelectedSplineControlPoints().Num() > 0)
			{
				EdMode->AutoUpdateDirtyLandscapeSplines();
			}
		}

		return false;
	}

	virtual void ResetAllowDuplication()
	{
		bAllowDuplication = true;
		bDuplicatingControlPoint = false;
		bUpdatingAddSegment = false;
		DuplicateDelay = 0;
		DuplicateDelayAccumulatedDrag = FVector::ZeroVector;
		DuplicateCachedRotation = FRotator::ZeroRotator;
		DuplicateCacheSplitSegmentParam = 0.0f;
		DuplicateCacheSplitSegmentTangentLenStart = 0.0f;
		DuplicateCacheSplitSegmentTangentLenEnd = 0.0f;
		DuplicateCacheSplitSegmentTangentLen = 0.0f;
	}

	virtual bool DuplicateControlPoint(FVector& InDrag)
	{
		if (InDrag.IsZero())
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_DuplicatePoint", "Duplicate Landscape Spline Point"));

		ULandscapeSplineControlPoint* SelectedControlPoint = *SplineSelection->GetSelectedSplineControlPoints().CreateConstIterator();
		ULandscapeSplinesComponent* SplinesComponent = SelectedControlPoint->GetOuterULandscapeSplinesComponent();
		FVector LocalDrag = SplinesComponent->GetComponentTransform().InverseTransformVector(InDrag);

		ULandscapeSplineSegment* SegmentToSplit = nullptr;

		if (SelectedControlPoint->ConnectedSegments.Num() > 0)
		{
			bool bHasPrevAngle = false;
			float PrevAngle = 0.0f;

			for (const FLandscapeSplineConnection& Connection : SelectedControlPoint->ConnectedSegments)
			{
				ULandscapeSplineControlPoint* AdjacentControlPoint = Connection.Segment->Connections[Connection.End == 1 ? 0 : 1].ControlPoint;
				FVector SegmentDirection = AdjacentControlPoint->Location - SelectedControlPoint->Location;
				if (SegmentDirection.IsZero())
				{
					continue;
				}

				float CurrentAngle = static_cast<float>(FMath::Acos(FVector::DotProduct(LocalDrag, SegmentDirection) / (LocalDrag.Size() * SegmentDirection.Size())));

				// Create a new segment if there is no segment within 90 degrees of drag direction.
				// Otherwise split segment that is closest to the drag direction.
				if ((SelectedControlPoint->ConnectedSegments.Num() == 1 && CurrentAngle < HALF_PI) ||
					(SelectedControlPoint->ConnectedSegments.Num() > 1 && (!bHasPrevAngle || CurrentAngle < PrevAngle)))
				{
					SegmentToSplit = Connection.Segment;
				}

				bHasPrevAngle = true;
				PrevAngle = CurrentAngle;
			}
		}

		FVector Location = SelectedControlPoint->Location + LocalDrag;
		DuplicateCachedRotation = SelectedControlPoint->Rotation;

		if (SegmentToSplit)
		{
			SplitSegment(SegmentToSplit, Location);

			UE::Widget::EWidgetMode WidgetMode = EdMode->GetModeManager()->GetWidgetMode(); 
			SplineSelection->SelectControlPoint(SplinesComponent->ControlPoints.Last());
			EdMode->GetModeManager()->SetWidgetMode(WidgetMode);
		}
		else
		{
			AddControlPoint(SplinesComponent, Location);
			bUpdatingAddSegment = true;
			GUnrealEd->RedrawLevelEditingViewports();
		}

		// Get newly-created control point
		SelectedControlPoint = *SplineSelection->GetSelectedSplineControlPoints().CreateConstIterator();

		if (bAutoChangeConnectionsOnMove)
		{
			SelectedControlPoint->AutoSetConnections(/*bIncludingValid =*/true);
		}

		SelectedControlPoint->UpdateSplinePoints(/*bUpdateCollision =*/false);

		return true;
	}

	// called when alt-dragging duplicated control point 
	virtual bool UpdateDuplicateControlPoint(FVector& InDrag)
	{
		ULandscapeSplineControlPoint* SelectedControlPoint = *SplineSelection->GetSelectedSplineControlPoints().CreateConstIterator();
		ULandscapeSplinesComponent* SplinesComponent = SelectedControlPoint->GetOuterULandscapeSplinesComponent();
		FVector LocalDrag = SplinesComponent->GetComponentTransform().InverseTransformVector(InDrag);
		FVector Location = SelectedControlPoint->Location + LocalDrag;

		if (bUpdatingAddSegment)
		{
			return UpdateAddSegment(SelectedControlPoint, Location);
		}

		return UpdateSplitSegment(SelectedControlPoint, Location);
	}

	virtual bool GetOverrideCursorVisibility(bool& bWantsOverride, bool& bHardwareCursorVisible, bool bSoftwareCursorVisible) const override
	{
		if (DraggingTangent_Segment)
		{
			bWantsOverride = true;
			bHardwareCursorVisible = true;
			bSoftwareCursorVisible = false;
			return true;
		}

		bWantsOverride = false;
		
		return false;
	}

	virtual bool PreConvertMouseMovement(FEditorViewportClient* InViewportClient) override
	{
		if (DraggingTangent_Segment)
		{
			InViewportClient->SetWidgetModeOverride(UE::Widget::WM_Translate);
			InViewportClient->SetCurrentWidgetAxis(EAxisList::X);
			return true;
		}

		return false;
	}

	virtual bool PostConvertMouseMovement(FEditorViewportClient* InViewportClient) override
	{
		if (DraggingTangent_Segment)
		{
			InViewportClient->SetWidgetModeOverride(UE::Widget::WM_Scale);
			InViewportClient->SetCurrentWidgetAxis(EAxisList::None);
			return true;
		}

		return false;
	}

	virtual bool InputDelta(FEditorViewportClient* InViewportClient, FViewport* InViewport, FVector& InDrag, FRotator& InRot, FVector& InScale) override
	{
		FVector Drag = InDrag;

		if (DraggingTangent_Segment)
		{
			InViewportClient->SetRequiredCursorOverride(/*WantOverride =*/true, EMouseCursor::GrabHandClosed);

			const ULandscapeSplinesComponent* SplinesComponent = DraggingTangent_Segment->GetOuterULandscapeSplinesComponent();
			FLandscapeSplineSegmentConnection& Connection = DraggingTangent_Segment->Connections[DraggingTangent_End];

			FVector StartLocation; FRotator StartRotation;
			Connection.ControlPoint->GetConnectionLocationAndRotation(Connection.SocketName, StartLocation, StartRotation);
			FVector ForwardVector = FQuatRotationMatrix(StartRotation.Quaternion()).TransformVector(FVector(1.0f, 0.0f, 0.0f));

			FVector DragLocal = SplinesComponent->GetComponentTransform().InverseTransformVector(Drag);
			float Angle = static_cast<float>(FMath::Acos(FVector::DotProduct(DragLocal, ForwardVector) / DragLocal.Size()));
			float OldTangentLen = Connection.TangentLen;
			Connection.TangentLen = static_cast<float>(DraggingTangent_Length + (Angle < HALF_PI ? 2.0 : -2.0) * DragLocal.Size());

			// Disallow a tangent of exactly 0 and don't allow tangents to flip
			if ((Connection.TangentLen > 0 && OldTangentLen < 0) || 
				(Connection.TangentLen < 0 && OldTangentLen > 0) ||
				 Connection.TangentLen == 0)
			{
				if (OldTangentLen > 0)
				{
					Connection.TangentLen = SMALL_NUMBER;
				}
				else
				{
					Connection.TangentLen = -SMALL_NUMBER;
				}
			}

			// Flipping the tangent is only allowed if not using a socket
			if (Connection.SocketName != NAME_None)
			{
				Connection.TangentLen = FMath::Max(SMALL_NUMBER, Connection.TangentLen);
			}

			DraggingTangent_Segment->UpdateSplinePoints(/*bUpdateCollision =*/false);

			return true;
		}

		TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		if (SelectedSplineControlPoints.Num() == 1 && InViewportClient->IsAltPressed() && InViewportClient->GetWidgetMode() == UE::Widget::WM_Translate && InViewportClient->GetCurrentWidgetAxis() != EAxisList::None)
		{
			static const int MaxDuplicationDelay = 3;

			if (bAllowDuplication)
			{
				if (DuplicateDelay < MaxDuplicationDelay)
				{
					DuplicateDelay++;
					DuplicateDelayAccumulatedDrag += Drag;

					return true;
				}
				else
				{
					Drag += DuplicateDelayAccumulatedDrag;
					DuplicateDelayAccumulatedDrag = FVector::ZeroVector;
				}

				bAllowDuplication = false;
				bDuplicatingControlPoint = true;

				return DuplicateControlPoint(Drag);
			}
			else
			{
				return UpdateDuplicateControlPoint(Drag);
			}
		}

		if (SelectedSplineControlPoints.Num() > 0 && InViewportClient->GetCurrentWidgetAxis() != EAxisList::None)
		{
			for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
			{
				const ULandscapeSplinesComponent* SplinesComponent = ControlPoint->GetOuterULandscapeSplinesComponent();

				ControlPoint->Location += SplinesComponent->GetComponentTransform().InverseTransformVector(Drag);

				FVector RotAxis; float RotAngle;
				InRot.Quaternion().ToAxisAndAngle(RotAxis, RotAngle);
				RotAxis = (SplinesComponent->GetComponentTransform().GetRotation().Inverse() * ControlPoint->Rotation.Quaternion().Inverse()).RotateVector(RotAxis);

				// Hack: for some reason FQuat.Rotator() Clamps to 0-360 range, so use .GetNormalized() to recover the original negative rotation.
				ControlPoint->Rotation += FQuat(RotAxis, RotAngle).Rotator().GetNormalized();

				ControlPoint->Rotation.Yaw = FRotator::NormalizeAxis(ControlPoint->Rotation.Yaw);
				ControlPoint->Rotation.Pitch = FMath::Clamp(ControlPoint->Rotation.Pitch, -85.0f, 85.0f);
				ControlPoint->Rotation.Roll = FMath::Clamp(ControlPoint->Rotation.Roll, -85.0f, 85.0f);

				if (bAutoChangeConnectionsOnMove)
				{
					ControlPoint->AutoSetConnections(/*bIncludingValid =*/true);
				}

				ControlPoint->UpdateSplinePoints(/*bUpdateCollision =*/false);
			}

			return true;
		}

		return false;
	}

	virtual bool BeginTransform(const FGizmoState& InState) override
	{
		const TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		const bool bShouldDuplicateSelectedControlPoints = 
			SelectedSplineControlPoints.Num() == 1 
			&& FSlateApplication::Get().GetModifierKeys().IsAltDown()
			&& InState.TransformMode == EGizmoTransformMode::Translate;
		return BeginTransformInternal(InState, bShouldDuplicateSelectedControlPoints);
	}

	bool BeginTransformInternal(const FGizmoState& InState, const bool bInIsDuplicating)
	{
		TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		checkSlow(SelectedSplineControlPoints.Num() > 0);
		bMovingControlPoint = true;

		if (bInIsDuplicating)
		{
			GEditor->BeginTransaction(LOCTEXT("LandscapeSpline_DuplicateControlPoint", "Duplicate Landscape Spline Control Point"));
		}
		else
		{
			GEditor->BeginTransaction(LOCTEXT("LandscapeSpline_ModifyControlPoint", "Modify Landscape Spline Control Point"));
		}

		for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
		{
			ControlPoint->Modify();
			ControlPoint->GetOuterULandscapeSplinesComponent()->Modify();
		}

		return false;
	}

	virtual bool EndTransform(const FGizmoState& InState) override
	{
		TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		bMovingControlPoint = false;

		for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
		{
			if (bDuplicatingControlPoint && bAutoRotateOnJoin)
			{
				ControlPoint->AutoCalcRotation(bAlwaysRotateForward);
			}

			ControlPoint->UpdateSplinePoints(/*bUpdateCollision =*/true);
		}

		ResetAllowDuplication();

		EdMode->AutoUpdateDirtyLandscapeSplines();
		GEditor->EndTransaction();

		return false; // We're not actually handling this case ourselves, just wrapping it in a transaction
	}

	void OnUndo()
	{
		if (EdMode && EdMode->IsToolActive(UE::Landscape::Editor::Private::Tool::Splines) && SplineSelection)
		{
			// The selection is transacted but the target isn't, so undoing a selection that retargeted restores the previous landscape's selection.
			// Changes made during undo/redo aren't transacted, so retarget to match the selection rather than modifying it.
			const TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();
			const TArray<ULandscapeSplineSegment*> SelectedSplineSegments = SplineSelection->GetSelectedSplineSegments();
			if (SelectedSplineControlPoints.Num() > 0)
			{
				RetargetToSplineElementLandscape(SelectedSplineControlPoints[0]);
			}
			else if (SelectedSplineSegments.Num() > 0)
			{
				RetargetToSplineElementLandscape(SelectedSplineSegments[0]);
			}

			SplineSelection->UpdatePropertiesWindows();
		}
	}

	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
	{
		if (SplineSelection && (World == EdMode->GetWorld()))
		{
			SplineSelection->ResetNavigationPath();
			SplineSelection->ClearSelection();
			DraggingTangent_Segment = nullptr;
		}
	}

	/** Whether the selection contains elements that couldn't be selected now (see CanEditTargetSplineOwner) */
	bool HasNonEditableSplineSelection() const
	{
		auto IsNonEditable = [this](const UObject* SplineElement)
		{
			return SplineElement && !CanEditTargetSplineOwner(SplineElement->GetTypedOuter<AActor>());
		};
		return Algo::AnyOf(SplineSelection->GetSelectedSplineControlPoints(), IsNonEditable)
			|| Algo::AnyOf(SplineSelection->GetSelectedSplineSegments(), IsNonEditable);
	}

	/** Retargeting, ending a Level Instance edit and undo/redo all update the target list */
	void OnTargetsListUpdated()
	{
		bRevalidateSplineSelection = true;
	}

	/** A removed level is garbage collected right away, so a selection in it can't wait for the revalidation in Tick */
	void OnPreLevelRemovedFromWorld(ULevel* InLevel, UWorld* InWorld)
	{
		SplineSelection->RemoveSelectionForLevel(InLevel);
	}

	virtual void Tick(FEditorViewportClient* ViewportClient, float DeltaTime) override
	{
		// Retargeting, ending a Level Instance edit and undo/redo (if the selection's landscape can't be targeted) can leave elements selected that
		// can't be edited. Re-entering replaces the selection with an empty one, since deselecting them here wouldn't be transacted. This can't be
		// done when the selection becomes non-editable, which can happen during a click, an editor selection change or an undo.
		if (bRevalidateSplineSelection)
		{
			bRevalidateSplineSelection = false;
			if (SplineSelection && HasNonEditableSplineSelection())
			{
				EdMode->ReenterCurrentTool();
			}
		}
	}

	virtual void EnterTool() override
	{
		GEditor->SelectNone(/*bNoteSelectionChange =*/true, /*bDeselectBSPSurfs =*/true, /*WarnAboutManyActors =*/false);
		SplineSelection = NewObject<ULandscapeSplineSelection>(GetTransientPackage(), TEXT("LandscapeSplineSelection"), RF_Transactional);
		bRevalidateSplineSelection = false;
		FEdModeLandscape::TargetsListUpdated.AddRaw(this, &FLandscapeToolSplines::OnTargetsListUpdated);
		FWorldDelegates::PreLevelRemovedFromWorld.AddRaw(this, &FLandscapeToolSplines::OnPreLevelRemovedFromWorld);

		for (const FLandscapeListInfo& Info : EdMode->GetLandscapeList())
		{
			Info.Info->ForAllSplineActors([this](TScriptInterface<ILandscapeSplineInterface> SplineOwner)
			{
				if (ULandscapeSplinesComponent* SplineComponent = SplineOwner->GetSplinesComponent())
				{
					SplineComponent->ShowSplineEditorMesh(/*bShow =*/true);
				}
			});
		}

		OnWorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FLandscapeToolSplines::OnWorldCleanup);
	}

	virtual void ExitTool() override
	{
		FEdModeLandscape::TargetsListUpdated.RemoveAll(this);
		FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);

		FWorldDelegates::OnWorldCleanup.Remove(OnWorldCleanupHandle);
		OnWorldCleanupHandle.Reset();

		SplineSelection->UpdatePropertiesWindows();

		for (const FLandscapeListInfo& Info : EdMode->GetLandscapeList())
		{
			Info.Info->ForAllSplineActors([this](TScriptInterface<ILandscapeSplineInterface> SplineOwner)
			{
				if (ULandscapeSplinesComponent* SplineComponent = SplineOwner->GetSplinesComponent())
				{
					SplineComponent->ShowSplineEditorMesh(/*bShow =*/false);
				}
			});
		}

		SplineSelection->ClearSelection();
		SplineSelection = nullptr;
	}

	virtual void Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI) override
	{
		// The editor can try to render the tool before the UpdateLandscapeEditorData command runs and the landscape editor realizes that the landscape has been hidden/deleted
		if (const ALandscapeProxy* LandscapeProxy = EdMode->CurrentToolTarget.LandscapeInfo.IsValid() ? EdMode->CurrentToolTarget.LandscapeInfo->GetLandscapeProxy() : nullptr)
		{
			for (ULandscapeSplineControlPoint* ControlPoint : SplineSelection->GetSelectedSplineControlPoints())
			{
				const ULandscapeSplinesComponent* SplinesComponent = ControlPoint->GetOuterULandscapeSplinesComponent();

				FVector HandlePos0 = SplinesComponent->GetComponentTransform().TransformPosition(ControlPoint->Location + ControlPoint->Rotation.Vector() * -20);
				FVector HandlePos1 = SplinesComponent->GetComponentTransform().TransformPosition(ControlPoint->Location + ControlPoint->Rotation.Vector() * 20);
				DrawDashedLine(PDI, HandlePos0, HandlePos1, FColor::White, 20, SDPG_Foreground);

				if (GLevelEditorModeTools().GetWidgetMode() == UE::Widget::WM_Scale && !Viewport->GetClient()->IsOrtho())
				{
					for (const FLandscapeSplineConnection& Connection : ControlPoint->ConnectedSegments)
					{
						FVector StartLocation; FRotator StartRotation;
						Connection.GetNearConnection().ControlPoint->GetConnectionLocationAndRotation(Connection.GetNearConnection().SocketName, StartLocation, StartRotation);

						FVector StartPos = SplinesComponent->GetComponentTransform().TransformPosition(StartLocation);
						FVector HandlePos = SplinesComponent->GetComponentTransform().TransformPosition(StartLocation + StartRotation.Vector() * Connection.GetNearConnection().TangentLen / 2);

						FColor TangentColor = (Connection.Segment == DraggingTangent_Segment && Connection.End == DraggingTangent_End) ? FColor::Yellow : FColor::White;
						PDI->DrawLine(StartPos, HandlePos, TangentColor, SDPG_Foreground);
						if (PDI->IsHitTesting()) PDI->SetHitProxy(new HLandscapeSplineProxy_Tangent(Connection.Segment, Connection.End));
						PDI->DrawPoint(HandlePos, TangentColor, 10.0f, SDPG_Foreground);
						if (PDI->IsHitTesting()) PDI->SetHitProxy(nullptr);
					}
				}
			}

			if (GLevelEditorModeTools().GetWidgetMode() == UE::Widget::WM_Scale && !Viewport->GetClient()->IsOrtho())
			{
				for (ULandscapeSplineSegment* Segment : SplineSelection->GetSelectedSplineSegments())
				{
					const ULandscapeSplinesComponent* SplinesComponent = Segment->GetOuterULandscapeSplinesComponent();
					for (int32 End = 0; End <= 1; End++)
					{
						const FLandscapeSplineSegmentConnection& Connection = Segment->Connections[End];

						FVector StartLocation; FRotator StartRotation;
						Connection.ControlPoint->GetConnectionLocationAndRotation(Connection.SocketName, StartLocation, StartRotation);

						FVector EndPos = SplinesComponent->GetComponentTransform().TransformPosition(StartLocation);
						FVector EndHandlePos = SplinesComponent->GetComponentTransform().TransformPosition(StartLocation + StartRotation.Vector() * Connection.TangentLen / 2);

						FColor TangentColor = (Segment == DraggingTangent_Segment && End == DraggingTangent_End) ? FColor::Yellow : FColor::White;
						PDI->DrawLine(EndPos, EndHandlePos, TangentColor, SDPG_Foreground);
						if (PDI->IsHitTesting()) PDI->SetHitProxy(new HLandscapeSplineProxy_Tangent(Segment, !!End));
						PDI->DrawPoint(EndHandlePos, TangentColor, 10.0f, SDPG_Foreground);
						if (PDI->IsHitTesting()) PDI->SetHitProxy(nullptr);
					}
				}
			}
		}
	}

	virtual bool OverrideSelection() const override
	{
		return true;
	}

	virtual bool IsSelectionAllowed(AActor* InActor, bool bInSelection) const override
	{
		// Only filter selection not deselection
		if (bInSelection)
		{
			return false;
		}

		return true;
	}

	virtual bool UsesTransformWidget() const override
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || DraggingTangent_Segment)
		{
			// The editor can try to render the transform widget before the landscape editor ticks and realizes that the landscape has been hidden/deleted
			return EdMode->CurrentToolTarget.LandscapeInfo.IsValid() && (EdMode->CurrentToolTarget.LandscapeInfo->GetLandscapeProxy() != nullptr);
		}

		return false;
	}

	virtual EAxisList::Type GetWidgetAxisToDraw(UE::Widget::EWidgetMode CheckMode) const override
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0)
		{
			if (CheckMode != UE::Widget::WM_Scale)
			{
				return EAxisList::XYZ;
			}
			else
			{
				return EAxisList::None;
			}
		}

		return EAxisList::None;
	}

	virtual FVector GetWidgetLocation() const override
	{
		TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		if (const ALandscapeProxy* LandscapeProxy = EdMode->CurrentToolTarget.LandscapeInfo.IsValid() ? EdMode->CurrentToolTarget.LandscapeInfo->GetLandscapeProxy() : nullptr)
		{
			if (DraggingTangent_Segment)
			{
				const FLandscapeSplineSegmentConnection& Connection = DraggingTangent_Segment->Connections[DraggingTangent_End];
				ULandscapeSplineControlPoint* ControlPoint = Connection.ControlPoint;
				ULandscapeSplinesComponent* SplinesComponent = ControlPoint->GetOuterULandscapeSplinesComponent();
				FVector StartLocation; FRotator StartRotation;
				ControlPoint->GetConnectionLocationAndRotation(Connection.SocketName, StartLocation, StartRotation);

				// Return tangent handle location.
				return SplinesComponent->GetComponentTransform().TransformPosition(StartLocation + StartRotation.Vector() * DraggingTangent_Length / 2);

			}
			else if (SelectedSplineControlPoints.Num() > 0)
			{
				ULandscapeSplineControlPoint* FirstPoint = *SelectedSplineControlPoints.CreateConstIterator();
				ULandscapeSplinesComponent* SplinesComponent = FirstPoint->GetOuterULandscapeSplinesComponent();
				return SplinesComponent->GetComponentTransform().TransformPosition(FirstPoint->Location);
			}
		}

		return FVector::ZeroVector;
	}

	virtual FMatrix GetWidgetRotation() const override
	{
		TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();

		const ALandscapeProxy* LandscapeProxy = EdMode->CurrentToolTarget.LandscapeInfo.IsValid() ? EdMode->CurrentToolTarget.LandscapeInfo->GetLandscapeProxy() : nullptr;
		if (LandscapeProxy)
		{
			if (DraggingTangent_Segment)
			{
				const FLandscapeSplineSegmentConnection& Connection = DraggingTangent_Segment->Connections[DraggingTangent_End];
				ULandscapeSplinesComponent* SplinesComponent = Connection.ControlPoint->GetOuterULandscapeSplinesComponent();
				FVector StartLocation; FRotator StartRotation;
				Connection.ControlPoint->GetConnectionLocationAndRotation(Connection.SocketName, StartLocation, StartRotation);
				return FQuatRotationTranslationMatrix(StartRotation.Quaternion() * SplinesComponent->GetComponentTransform().GetRotation(), FVector::ZeroVector);
			}
			else if (SelectedSplineControlPoints.Num() > 0)
			{
				ULandscapeSplineControlPoint* FirstPoint = *SelectedSplineControlPoints.CreateConstIterator();
				ULandscapeSplinesComponent* SplinesComponent = FirstPoint->GetOuterULandscapeSplinesComponent();
				return FQuatRotationTranslationMatrix(FirstPoint->Rotation.Quaternion() * SplinesComponent->GetComponentTransform().GetRotation(), FVector::ZeroVector);
			}
		}

		return FMatrix::Identity;
	}

	virtual EEditAction::Type GetActionEditDuplicate() override
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0)
		{
			return EEditAction::Process;
		}

		return EEditAction::Skip;
	}

	virtual EEditAction::Type GetActionEditDelete() override
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0)
		{
			return EEditAction::Process;
		}

		return EEditAction::Skip;
	}

	virtual EEditAction::Type GetActionEditCut() override
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0)
		{
			return EEditAction::Process;
		}

		return EEditAction::Skip;
	}

	virtual EEditAction::Type GetActionEditCopy() override
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0)
		{
			return EEditAction::Process;
		}

		return EEditAction::Skip;
	}

	virtual EEditAction::Type GetActionEditPaste() override
	{
		FString PasteString;
		FPlatformApplicationMisc::ClipboardPaste(PasteString);
		if (PasteString.StartsWith(FLandscapeSplineTextObjectFactory::SplineBeginTag))
		{
			return EEditAction::Process;
		}

		return EEditAction::Skip;
	}

	virtual bool ProcessEditDuplicate() override
	{
		InternalProcessEditDuplicate();
		return true;
	}

	virtual bool ProcessEditDelete() override
	{
		InternalProcessEditDelete();
		return true;
	}

	virtual bool ProcessEditCut() override
	{
		InternalProcessEditCut();
		return true;
	}

	virtual bool ProcessEditCopy() override
	{
		InternalProcessEditCopy();
		return true;
	}

	virtual bool ProcessEditPaste() override
	{
		InternalProcessEditPaste();
		return true;
	}

	void InternalProcessEditDuplicate()
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0)
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_Duplicate", "Duplicate Landscape Splines"));

			FString Data;
			InternalProcessEditCopy(&Data);
			InternalProcessEditPaste(&Data, /*bOffset =*/true);
		}
	}

	void InternalProcessEditDelete()
	{
		// Copy the selected control points and segments into local arrays before deletion, since DeleteControlPoint and DeleteSegment 
		// modify the active selection as a side effect. Iterating over the copies avoids mutating the container mid-loop.
		const TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();
		const TArray<ULandscapeSplineSegment*> SelectedSplineSegments = SplineSelection->GetSelectedSplineSegments();
		TSet<ULandscapeSplinesComponent*> AffectedSplineComponents;

		if (SelectedSplineControlPoints.Num() > 0 || SelectedSplineSegments.Num() > 0)
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_Delete", "Delete Landscape Splines"));

			for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
			{
				AffectedSplineComponents.Add(ControlPoint->GetOuterSafe());
				DeleteControlPoint(ControlPoint, bDeleteLooseEnds);
			}
			for (ULandscapeSplineSegment* Segment : SelectedSplineSegments)
			{
				AffectedSplineComponents.Add(Segment->GetOuterSafe());
				DeleteSegment(Segment, bDeleteLooseEnds);
			}
			SplineSelection->ClearSelection();
		}

		for (ULandscapeSplinesComponent* Component : AffectedSplineComponents)
		{
			// Could have nulls here because deleting control points might have already deleted some segments.
			if (Component)
			{
				Component->CheckSplinesValid();
			}
		}
	}

	void InternalProcessEditCut()
	{
		if (SplineSelection->GetSelectedSplineControlPoints().Num() > 0 || SplineSelection->GetSelectedSplineSegments().Num() > 0)
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_Cut", "Cut Landscape Splines"));

			InternalProcessEditCopy();
			InternalProcessEditDelete();
		}
	}

	void InternalProcessEditCopy(FString* OutData = nullptr)
	{
		bool bFirstSplineLocation = true;
		FVector SplineLocation;

		auto GetSplineLocation = [&bFirstSplineLocation, &SplineLocation](ULandscapeSplineControlPoint* ControlPoint, const FVector& Location)
		{
			if (bFirstSplineLocation)
			{
				ILandscapeSplineInterface* SplineOwner = ControlPoint->GetOuterULandscapeSplinesComponent()->GetSplineOwner();
				const FTransform LocalToWorld = ControlPoint->GetOuterULandscapeSplinesComponent()->GetComponentTransform();
				SplineLocation = LocalToWorld.TransformPosition(ControlPoint->Location);
				bFirstSplineLocation = false;
			}
		};

		TArray<ULandscapeSplineControlPoint*> SelectedSplineControlPoints = SplineSelection->GetSelectedSplineControlPoints();
		TArray<ULandscapeSplineSegment*> SelectedSplineSegments = SplineSelection->GetSelectedSplineSegments();

		if (SelectedSplineControlPoints.Num() > 0 || SelectedSplineSegments.Num() > 0)
		{
			TArray<UObject*> Objects;
			Objects.Reserve(SelectedSplineControlPoints.Num() + SelectedSplineSegments.Num() * 3); // worst case

			// Control Points then segments
			for (ULandscapeSplineControlPoint* ControlPoint : SelectedSplineControlPoints)
			{
				GetSplineLocation(ControlPoint, ControlPoint->Location);
				Objects.Add(ControlPoint);
			}
			for (ULandscapeSplineSegment* Segment : SelectedSplineSegments)
			{
				GetSplineLocation(Segment->Connections[0].ControlPoint, Segment->Connections[0].ControlPoint->Location);
				Objects.AddUnique(Segment->Connections[0].ControlPoint);
				Objects.AddUnique(Segment->Connections[1].ControlPoint);
			}
			for (ULandscapeSplineSegment* Segment : SelectedSplineSegments)
			{
				Objects.Add(Segment);
			}

			// Perform export to text format
			FStringOutputDevice Ar;
			const FExportObjectInnerContext Context;

			Ar.Logf(TEXT("%s\r\n"), *FLandscapeSplineTextObjectFactory::SplineBeginTag);
			Ar.Logf(TEXT("%s%s\r\n"), *FLandscapeSplineTextObjectFactory::SplineLocationTag, *SplineLocation.ToString());
			for (UObject* Object : Objects)
			{
				UExporter::ExportToOutputDevice(&Context, Object, nullptr, Ar, TEXT("copy"), 3, PPF_ExportsNotFullyQualified | PPF_Copy | PPF_Delimited, false, Object->GetOuter());
			}
			Ar.Logf(TEXT("%s\r\n"), *FLandscapeSplineTextObjectFactory::SplineEndTag);

			if (OutData != nullptr)
			{
				*OutData = MoveTemp(Ar);
			}
			else
			{
				FPlatformApplicationMisc::ClipboardCopy(*Ar);
			}
		}
	}

	void InternalProcessEditPaste(FString* InData = nullptr, bool bOffset = false)
	{
		FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_Paste", "Paste Landscape Splines"));

		TScriptInterface<ILandscapeSplineInterface> SplineOwner;
		const bool bGridBased = EdMode->IsGridBased();
		if (bGridBased)
		{
			if (ULandscapeInfo* CurrentLandscapeInfo = EdMode->CurrentToolTarget.LandscapeInfo.Get())
			{
				SplineOwner = CurrentLandscapeInfo->CreateSplineActor(FVector::ZeroVector);
			}
		}
		else
		{
			SplineOwner = EdMode->CurrentToolTarget.LandscapeInfo->GetCurrentLevelLandscapeProxy(/*bRegistered =*/true);
		}

		if (!SplineOwner)
		{
			return;
		}
		
		ULandscapeSplinesComponent* SplineComponent = SplineOwner->GetSplinesComponent();
		if (!SplineComponent)
		{
			SplineOwner->CreateSplineComponent();
			SplineComponent = SplineOwner->GetSplinesComponent();
			check(SplineComponent);
		}
		
		SplineComponent->Modify();

		const TCHAR* Data = nullptr;
		FString PasteString;
		if (InData != nullptr)
		{
			Data = **InData;
		}
		else
		{
			FPlatformApplicationMisc::ClipboardPaste(PasteString);
			Data = *PasteString;
		}

		FLandscapeSplineTextObjectFactory Factory;
		TArray<UObject*> OutObjects = Factory.ImportSplines(SplineComponent, Data);

		if (ALandscapeSplineActor* SplineActor = Cast<ALandscapeSplineActor>(SplineOwner.GetObject()))
		{
			SplineActor->SetActorLocation(Factory.SplineLocation);
		}

		if (bOffset)
		{
			for (UObject* Object : OutObjects)
			{
				ULandscapeSplineControlPoint* ControlPoint = Cast<ULandscapeSplineControlPoint>(Object);
				if (ControlPoint != nullptr)
				{
					ControlPoint->Location += FVector(500, 500, 0);
					ControlPoint->UpdateSplinePoints();
				}
			}
		}

		SplineComponent->CheckSplinesValid();
	}

protected:
	// Begin FEditorUndoClient
	virtual void PostUndo(bool bSuccess) override { OnUndo(); }
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }
	// End of FEditorUndoClient

protected:
	FEdModeLandscape* EdMode;
	TObjectPtr<ULandscapeInfo> LandscapeInfo;

	/** Tracks the selected points/segments and handles linear spline navigation */
	TObjectPtr<ULandscapeSplineSelection> SplineSelection;
	/** Set when the selection may have become non-editable, so that it's checked on the next tick */
	uint32 bRevalidateSplineSelection : 1;

	FDelegateHandle OnWorldCleanupHandle;

	TObjectPtr<ULandscapeSplineSegment> DraggingTangent_Segment;
	float DraggingTangent_Length;
	ECoordSystem DraggingTangent_CacheCoordSpace;
	uint32 DraggingTangent_End : 1;

	uint32 bMovingControlPoint : 1;

	uint32 bAutoRotateOnJoin : 1;
	uint32 bAlwaysRotateForward : 1;
	uint32 bAutoChangeConnectionsOnMove : 1;
	uint32 bDeleteLooseEnds : 1;
	uint32 bCopyMeshToNewControlPoint : 1;

	/** Alt-drag: True when control point may be duplicated. */
	uint32 bAllowDuplication : 1;

	/** Alt-drag: True when in process of duplicating a control point. */
	uint32 bDuplicatingControlPoint : 1;

	/** Alt-drag: True when in process of adding end segment. */
	uint32 bUpdatingAddSegment : 1;

	/** Alt-drag: Delays duplicating control point to accumulate sufficient drag input offset. */
	uint32 DuplicateDelay;

	/** Alt-drag: Accumulates delayed drag offset. */
	FVector DuplicateDelayAccumulatedDrag;

	/** Alt-drag: Cached control point rotation when adding new control point at end of the spline. */
	FRotator DuplicateCachedRotation;

	/** Alt-drag: Cached segment parameter for split segment at new control point */
	float DuplicateCacheSplitSegmentParam;

	/** Alt-drag: Cached pre-split segment start tangent length. */
	float DuplicateCacheSplitSegmentTangentLenStart;

	/** Alt-drag: Cached pre-split segment end tangent length. */
	float DuplicateCacheSplitSegmentTangentLenEnd;

	/** Alt-drag: Cached tangent length for split segment at new control point. */
	float DuplicateCacheSplitSegmentTangentLen;

	friend FEdModeLandscape;
};


bool FEdModeLandscape::HasSelectedSplineSegments() const
{
	return SplinesTool && (SplinesTool->SplineSelection->GetSelectedSplineSegments().Num() > 0);
}

bool FEdModeLandscape::HasAdjacentLinearSplineConnection(ESplineNavigationFlags Flags) const
{
	if (!SplinesTool)
	{
		return false;
	}

	// check only one selection mode is set
	check(FMath::CountBits(static_cast<uint8>(Flags & ESplineNavigationFlags::SelectModeMask)) == 1);

	if (EnumHasAllFlags(Flags, ESplineNavigationFlags::SegmentSelectModeEnabled))
	{
		return SplinesTool->SplineSelection->HasAdjacentSegmentInLinearPath(Flags);
	}
	else
	{
		return SplinesTool->SplineSelection->HasAdjacentControlPointInLinearPath(Flags);
	}
}

bool FEdModeLandscape::HasEndLinearSplineConnection(ESplineNavigationFlags Flags) const
{
	if (!SplinesTool)
	{
		return false;
	}
	// check only one selection mode is set
	check(FMath::CountBits(static_cast<uint8>(Flags & ESplineNavigationFlags::SelectModeMask)) == 1);

	if (EnumHasAllFlags(Flags, ESplineNavigationFlags::SegmentSelectModeEnabled))
	{
		const ULandscapeSplineSegment* EndSegment = SplinesTool->SplineSelection->GetEndSegmentInLinearPath(Flags);
		return EndSegment != nullptr && !EndSegment->IsSplineSelected() && SplinesTool->SplineSelection->IsSelectionValidForNavigation();
	}
	else
	{
		const ULandscapeSplineControlPoint* EndControlPoint = SplinesTool->SplineSelection->GetEndControlPointInLinearPath(Flags);
		return EndControlPoint != nullptr && !EndControlPoint->IsSplineSelected() && SplinesTool->SplineSelection->IsSelectionValidForNavigation();
	}
}

void FEdModeLandscape::FlipSelectedSplineSegments()
{
	if (!SplinesTool)
	{
		return;
	}

	// Do Flip
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_FlipSegments", "Flip Selected Landscape Spline Segments"));
	SplinesTool->FlipSelectedSplineSegments();
}

void FEdModeLandscape::ShowSplineProperties()
{
	if (SplinesTool)
	{
		SplinesTool->ShowSplineProperties();
	}
}

void FEdModeLandscape::GetSelectedSplineOwners(TSet<AActor*>& SelectedSplineOwners) const
{
	for (ULandscapeSplineSegment* Segment : SplinesTool->SplineSelection->GetSelectedSplineSegments())
	{
		SelectedSplineOwners.Add(Segment->GetTypedOuter<AActor>());
	}

	for (ULandscapeSplineControlPoint* ControlPoint : SplinesTool->SplineSelection->GetSelectedSplineControlPoints())
	{
		SelectedSplineOwners.Add(ControlPoint->GetTypedOuter<AActor>());
	}
}

void FEdModeLandscape::SelectAllSplineControlPoints(ESplineNavigationFlags Flags)
{
	check(EnumOnlyContainsFlags(Flags, ESplineNavigationFlags::AddToSelection));

	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectAllPoints", "Select All Landscape Spline Points"));

	ULandscapeInfo* CurrentLandscapeInfo = CurrentToolTarget.LandscapeInfo.Get();
	if (SplinesTool && CurrentLandscapeInfo)
	{
		if (!EnumHasAllFlags(Flags, ESplineNavigationFlags::AddToSelection))
		{
			SplinesTool->SplineSelection->ClearSelection();
		}
		SplinesTool->SplineSelection->SelectAllControlPoints(*CurrentLandscapeInfo);
		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SelectAllSplineSegments(ESplineNavigationFlags Flags)
{
	check(EnumOnlyContainsFlags(Flags, ESplineNavigationFlags::AddToSelection));

	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectAllSegments", "Select All Landscape Spline Segments"));

	ULandscapeInfo* CurrentLandscapeInfo = CurrentToolTarget.LandscapeInfo.Get();
	if (SplinesTool && CurrentLandscapeInfo)
	{
		if (!EnumHasAllFlags(Flags, ESplineNavigationFlags::AddToSelection))
		{
			SplinesTool->SplineSelection->ClearSelection();
		}
		SplinesTool->SplineSelection->SelectAllSplineSegments(*CurrentLandscapeInfo);
		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SelectAllConnectedSplineControlPoints()
{
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectConnectedPoints", "Select Landscape Spline Connected Points"));

	if (SplinesTool)
	{
		SplinesTool->SplineSelection->SelectAdjacentControlPoints();
		SplinesTool->SplineSelection->ClearSelectedSegments();
		SplinesTool->SplineSelection->SelectConnected();

		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SelectAllConnectedSplineSegments()
{
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectConnectedSegments", "Select Landscape Spline Connected Segments"));

	if (SplinesTool)
	{
		SplinesTool->SplineSelection->SelectAdjacentSegments();
		SplinesTool->SplineSelection->ClearSelectedControlPoints();
		SplinesTool->SplineSelection->SelectConnected();

		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SelectAdjacentLinearSplineElement(ESplineNavigationFlags Flags) const
{
	if (SplinesTool)
	{
		// check only one selection mode is set
		check(FMath::CountBits(static_cast<uint8>(Flags & ESplineNavigationFlags::SelectModeMask)) == 1);
		const bool bAddToSelection = EnumHasAllFlags(Flags, ESplineNavigationFlags::AddToSelection);

		if (EnumHasAllFlags(Flags, ESplineNavigationFlags::SegmentSelectModeEnabled))
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectAdjacentSegment", "Select Landscape Spline Segment"));
			ULandscapeSplineSegment* AdjacentSegment = SplinesTool->SplineSelection->GetAdjacentSegmentInLinearPath(Flags);

			// SelectSegment will reset selection unless AddToSelection flag is passed
			SplinesTool->SplineSelection->SelectSegment(AdjacentSegment, bAddToSelection ? ESplineNavigationFlags::AddToSelection : ESplineNavigationFlags::None);

			// When AddToSelection is set, SelectSegment will not clear control points
			SplinesTool->SplineSelection->ClearSelectedControlPoints();
		}
		else 
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectAdjacentPoint", "Select Landscape Spline Point"));
			ULandscapeSplineControlPoint* AdjacentPoint = SplinesTool->SplineSelection->GetAdjacentControlPointInPath(Flags);

			// SelectSegment will reset selection unless AddToSelection flag is passed
			SplinesTool->SplineSelection->SelectControlPoint(AdjacentPoint, bAddToSelection ? ESplineNavigationFlags::AddToSelection : ESplineNavigationFlags::None);

			// When AddToSelection is set, SelectControlPoint will not clear Segments
			SplinesTool->SplineSelection->ClearSelectedSegments();
		}
		
		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SelectEndLinearSplineElement(ESplineNavigationFlags Flags) const
{
	if (SplinesTool)
	{
		// check only one selection mode is set
		check(FMath::CountBits(static_cast<uint8>(Flags & ESplineNavigationFlags::SelectModeMask)) == 1);

		if (EnumHasAllFlags(Flags, ESplineNavigationFlags::SegmentSelectModeEnabled))
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectEndSegment", "Select Landscape Spline Segment"));

			ULandscapeSplineSegment* EndSegment = SplinesTool->SplineSelection->GetEndSegmentInLinearPath(Flags);
			if (EndSegment != nullptr)
			{
				SplinesTool->SplineSelection->SelectSegment(EndSegment, ESplineNavigationFlags::UpdatePropertiesWindows);
			}
		}
		else
		{
			FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_SelectEndPoint", "Select Landscape Spline Point"));

			ULandscapeSplineControlPoint* EndPoint = SplinesTool->SplineSelection->GetEndControlPointInLinearPath(Flags);
			if (EndPoint != nullptr)
			{
				SplinesTool->SplineSelection->SelectControlPoint(EndPoint, ESplineNavigationFlags::UpdatePropertiesWindows);
			}
		}
	}
}

void FEdModeLandscape::SelectSplineControlPointsFromCurrentSegmentSelection() const
{
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_ConvertToPoints", "Switch selected Segments to Points"));

	if (SplinesTool)
	{
		SplinesTool->SplineSelection->SelectAdjacentControlPoints();
		SplinesTool->SplineSelection->ClearSelectedSegments();
		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SelectSplineSegmentsFromCurrentControlPointSelection() const
{
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_ConvertToSegments", "Switch selected Points to Segments"));

	if (SplinesTool)
	{
		SplinesTool->SplineSelection->SelectAdjacentSegments();
		SplinesTool->SplineSelection->ClearSelectedControlPoints();
		SplinesTool->SplineSelection->UpdatePropertiesWindows();
	}
}

void FEdModeLandscape::SplineMoveToCurrentLevel()
{
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_MoveToCurrentLevel", "Move Landscape Spline to current level"));

	if (SplinesTool)
	{
		// Select all connected control points
		SplinesTool->SplineSelection->SelectAdjacentSegments();
		SplinesTool->SplineSelection->SelectAdjacentControlPoints();
		SplinesTool->SplineSelection->SelectConnected();

		SplinesTool->MoveSelectedToLevel();

		SplinesTool->SplineSelection->ClearSelection();
	}
}

bool FEdModeLandscape::CanMoveSplineToCurrentLevel() const
{
	if (SplinesTool)
	{
		return SplinesTool->CanMoveSelectedToLevel();
	}

	return false;
}

void FEdModeLandscape::UpdateSplineMeshLevels()
{
	FScopedTransaction Transaction(LOCTEXT("LandscapeSpline_UpdateSplineMeshes", "Update Spline Meshes Level"));

	if(SplinesTool)
	{
		SelectAllConnectedSplineSegments();

		SplinesTool->UpdateSplineMeshLevels();
	}
}

void FEdModeLandscape::SetbUseAutoRotateOnJoin(bool InbAutoRotateOnJoin)
{
	if (SplinesTool)
	{
		SplinesTool->bAutoRotateOnJoin = InbAutoRotateOnJoin;
	}
}

bool FEdModeLandscape::GetbUseAutoRotateOnJoin()
{
	if (SplinesTool)
	{
		return SplinesTool->bAutoRotateOnJoin;
	}
	return true; // default value
}

void FEdModeLandscape::SetbAlwaysRotateForward(bool InbAlwaysRotateForward)
{
	if (SplinesTool)
	{
		SplinesTool->bAlwaysRotateForward = InbAlwaysRotateForward;
	}
}

bool FEdModeLandscape::GetbAlwaysRotateForward()
{
	if (SplinesTool)
	{
		return SplinesTool->bAlwaysRotateForward;
	}
	return false; // default value
}

void FEdModeLandscape::InitializeTool_Splines()
{
	auto Tool_Splines = MakeUnique<FLandscapeToolSplines>(this);
	Tool_Splines->ValidBrushes.Add("BrushSet_Splines");
	SplinesTool = Tool_Splines.Get();
	LandscapeTools.Add(MoveTemp(Tool_Splines));
}

#undef LOCTEXT_NAMESPACE
