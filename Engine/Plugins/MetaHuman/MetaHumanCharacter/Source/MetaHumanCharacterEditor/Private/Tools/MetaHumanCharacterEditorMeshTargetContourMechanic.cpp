// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshTargetContourMechanic.h"

#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolObjects.h"
#include "LandmarkConfigIdentityHelper.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorLandmarkTracker.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorMeshImportTargetScene.h"
#include "MetaHumanCharacterEditorMeshImportTool.h"
#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanIdentityPose.h"
#include "BaseGizmos/GizmoViewContext.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "Misc/FileHelper.h"

static TAutoConsoleVariable<bool> CVarMetaHumanDebugSaveFaceTrackingPNG(
	TEXT("mh.Debug.SaveFaceTrackingPNG"),
	false,
	TEXT("If true, saves captured face tracking images as PNG files to Project/Saved/FaceTracking/\n")
	TEXT("Usage: mh.Debug.SaveFaceTrackingPNG 1 (enable) or 0 (disable)"),
	ECVF_Default);

#define LOCTEXT_NAMESPACE "MetaHumanCharacterMeshTargetContourMechanic"

void UMeshTargetContourMechanic::Setup(UInteractiveTool* InParentTool)
{
	Super::Setup(InParentTool);
	
	if (UInteractiveToolManager* ToolManager = ParentTool->GetToolManager())
	{
		if (IToolsContextQueriesAPI* QueriesAPI = ToolManager->GetContextQueriesAPI())
		{
			TargetWorld = QueriesAPI->GetCurrentEditingWorld();
		}
	}

	if (TargetWorld)
	{
		UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);

		const FVector2D ImageSize = GetImageSize();
		RenderTarget->InitAutoFormat(ImageSize.X, ImageSize.Y);
		RenderTarget->UpdateResourceImmediate(false);

		SceneCaptureComponent = NewObject<USceneCaptureComponent2D>(GetTransientPackage(), NAME_None, RF_Transient);
		SceneCaptureComponent->TextureTarget = RenderTarget;
		SceneCaptureComponent->CaptureSource = ESceneCaptureSource::SCS_FinalToneCurveHDR;
		SceneCaptureComponent->bCaptureEveryFrame = false;
		SceneCaptureComponent->bCaptureOnMovement = false;
		SceneCaptureComponent->bAlwaysPersistRenderingState = true;
		
		SceneCaptureComponent->RegisterComponentWithWorld(TargetWorld);
	}
	
	LandmarkTracker = NewObject<UMetaHumanCharacterEditorLandmarkTracker>(this);
	LandmarkTracker->LoadTrackers();
	
	if (TargetWorld)
	{
		SplinesActor = TargetWorld->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	}
}

void UMeshTargetContourMechanic::Shutdown()
{
	Super::Shutdown();

	if (SceneCaptureComponent)
	{
		SceneCaptureComponent->DestroyComponent();
		SceneCaptureComponent = nullptr;
	}
	
	if (SplinesActor != nullptr)
	{
		SplinesActor->Destroy();
		SplinesActor = nullptr;
	}
}

void UMeshTargetContourMechanic::Initialize(TObjectPtr<UMetaHumanCharacter> InMetaHumanCharacter,
	TObjectPtr<UMetaHumanCharacterEditorMeshImportTargetScene> InMeshTargetScene)
{
	MetaHumanCharacter = InMetaHumanCharacter;
	MeshTargetScene = InMeshTargetScene;
}

TSharedPtr<FMetaHumanCurveDataController> UMeshTargetContourMechanic::GetCurveDataController() const
{
	return LandmarkTracker ? LandmarkTracker->GetCurveDataController() : nullptr;
}

UTextureRenderTarget2D* UMeshTargetContourMechanic::GetRenderTarget() const
{
	return SceneCaptureComponent ? SceneCaptureComponent->TextureTarget : nullptr;
}

bool UMeshTargetContourMechanic::TrackFaceInCurrentView(const FVector& InMeshOffset)
{
	FViewCameraState ViewState;
	GetParentTool()->GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(ViewState);

	if (!SceneCaptureComponent)
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Error capturing scene to track face landmarks");
		return false;
	}

	const FVector2D ImageSize = GetImageSize();
	UTextureRenderTarget2D* RenderTarget = SceneCaptureComponent->TextureTarget;
	if (RenderTarget)
	{
		RenderTarget->InitAutoFormat(ImageSize.X, ImageSize.Y);
		RenderTarget->UpdateResourceImmediate(false);
	}

	SceneCaptureComponent->SetWorldRotation(ViewState.Orientation.Rotator());
	if (ViewState.bIsOrthographic)
	{
		SceneCaptureComponent->ProjectionType = ECameraProjectionMode::Orthographic;
		SceneCaptureComponent->OrthoWidth = ViewState.OrthoWorldCoordinateWidth;

		constexpr float BackUpDist = 1000.0f;
		SceneCaptureComponent->SetWorldLocation(ViewState.Position - SceneCaptureComponent->GetForwardVector() * BackUpDist);
	}
	else
	{
		SceneCaptureComponent->ProjectionType = ECameraProjectionMode::Perspective;
		SceneCaptureComponent->FOVAngle = ViewState.HorizontalFOVDegrees;
		SceneCaptureComponent->SetWorldLocation(ViewState.Position);
	}

	// Hide character from scene capture
	TScriptInterface<IMetaHumanCharacterEditorActorInterface> MetaHumanCharacterActor = nullptr;
	if (const TSharedRef<FMetaHumanCharacterEditorData>* EditorData = UMetaHumanCharacterEditorSubsystem::Get()->GetMetaHumanCharacterEditorData(MetaHumanCharacter))
	{
		for (TWeakInterfacePtr<IMetaHumanCharacterEditorActorInterface> CharacterActor : (*EditorData)->CharacterActorList)
		{
			if (CharacterActor.IsValid())
			{
				MetaHumanCharacterActor = CharacterActor.ToScriptInterface();
			}
		}
	}

	if (MetaHumanCharacterActor)
	{
		const USkeletalMeshComponent* FaceSkelMeshComponent = MetaHumanCharacterActor->GetFaceComponent();
		const USkeletalMeshComponent* BodySkelMeshComponent = MetaHumanCharacterActor->GetBodyComponent();

		SceneCaptureComponent->HideComponent(const_cast<USkeletalMeshComponent*>(FaceSkelMeshComponent));
		SceneCaptureComponent->HideComponent(const_cast<USkeletalMeshComponent*>(BodySkelMeshComponent));
		MetaHumanCharacterActor->SetHairVisibilityState(EMetaHumanHairVisibilityState::Hidden);
		MetaHumanCharacterActor->SetClothingVisibilityState(EMetaHumanClothingVisibilityState::Hidden);
	}	

	SceneCaptureComponent->CaptureScene();

	if (MetaHumanCharacterActor)
	{
		MetaHumanCharacterActor->SetHairVisibilityState(EMetaHumanHairVisibilityState::Shown);
		MetaHumanCharacterActor->SetClothingVisibilityState(EMetaHumanClothingVisibilityState::Shown);
	}

	TArray<FColor> ImageToTrack;
	if (UKismetRenderingLibrary::ReadRenderTarget(SceneCaptureComponent, SceneCaptureComponent->TextureTarget, ImageToTrack))
	{
		FFrameTrackingContourData TrackingContourData = LandmarkTracker->TrackImage(ImageToTrack, ImageSize.X, ImageSize.Y);

		if (TrackingContourData.ContainsData())
		{
			Set2DContourData(TrackingContourData);
			CapturedMeshOffset = InMeshOffset;
			bHasManualTrackingResults = true;
		}
		else
		{
			UE_LOGF(LogMetaHumanCharacterEditor, Error, "Failed to track face landmarks from image captured from scene");
			return false;
		}

	}
	else
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Error capturing scene to track face landmarks");
		return false;
	}

	return true;
}

bool UMeshTargetContourMechanic::TrackFaceWithAutoFraming(const FVector& InMeshOffset)
{
	if (!SceneCaptureComponent)
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Error capturing scene to track face landmarks");
		return false;
	}
	
	const FVector2D ImageSize = GetImageSize();
    UTextureRenderTarget2D* RenderTarget = SceneCaptureComponent->TextureTarget;
    if (RenderTarget)
    {
		RenderTarget->InitAutoFormat(ImageSize.X, ImageSize.Y);
		RenderTarget->UpdateResourceImmediate(false);
    }

	FBox HeadBounds = CalculateHeadBounds();
	if (!HeadBounds.IsValid)
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Failed to calculate head bounds for auto-framing");
		return false;
	}

	//TODO: Test around a bit more with magic values, maybe think about storing them/exposing

	// Position camera to frame the head
	FVector HeadCenter = HeadBounds.GetCenter();
	FVector HeadExtent = HeadBounds.GetExtent();
	float HeadSize = HeadExtent.Size();

	if(HeadSize == 0.f)
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Degenerate bounding box for head.");
		return false;
	}

	// 1.8 value determines how far away from head center we place the camera
	float CameraDistance = HeadSize * 1.8f;
	// 0.2 value here is for raising the camera slightly for better result ( with combined meshes we usually won't get just head but also parts of the upper torso as well )
	FVector CameraOffset = FVector(0, CameraDistance, HeadSize * 0.2f);
	FVector CameraPosition = HeadCenter + CameraOffset;
	FRotator CameraRotation = (HeadCenter - CameraPosition).Rotation();

	// Fill Ratio controls how much of the frame the head fills, larger values mean the head will be smaller in frame and 2.f value means head will take around half of the frame
	const float TargetFillRatio = 2.f;
	float FOVRadians = 2.0f * FMath::Atan(HeadSize / (CameraDistance * TargetFillRatio));
	// -35.0f: Minimum FOV in degrees - prevents too narrow view
	// 110.0f: Maximum FOV in degrees - prevents too wide distortion
	float FOVDegrees = FMath::Clamp(FMath::RadiansToDegrees(FOVRadians), 35.0f, 110.0f);

	SceneCaptureComponent->SetWorldLocation(CameraPosition);
	SceneCaptureComponent->SetWorldRotation(CameraRotation);
	SceneCaptureComponent->ProjectionType = ECameraProjectionMode::Perspective;
	SceneCaptureComponent->FOVAngle = FOVDegrees;

	// Hide character from scene capture
	if (const TSharedRef<FMetaHumanCharacterEditorData>* EditorData = UMetaHumanCharacterEditorSubsystem::Get()->GetMetaHumanCharacterEditorData(MetaHumanCharacter))
	{
		for (TWeakInterfacePtr<IMetaHumanCharacterEditorActorInterface> CharacterActor : (*EditorData)->CharacterActorList)
		{
			if (CharacterActor.IsValid())
			{
				TScriptInterface<IMetaHumanCharacterEditorActorInterface> MetaHumanCharacterActor = CharacterActor.ToScriptInterface();
				const USkeletalMeshComponent* FaceSkelMeshComponent = MetaHumanCharacterActor->GetFaceComponent();
				const USkeletalMeshComponent* BodySkelMeshComponent = MetaHumanCharacterActor->GetBodyComponent();

				SceneCaptureComponent->HideComponent(const_cast<USkeletalMeshComponent*>(FaceSkelMeshComponent));
				SceneCaptureComponent->HideComponent(const_cast<USkeletalMeshComponent*>(BodySkelMeshComponent));
			}
		}
	}

	// Capture the scene
	SceneCaptureComponent->CaptureScene();

	// Read render target and track landmarks
	TArray<FColor> ImageToTrack;
	if (!UKismetRenderingLibrary::ReadRenderTarget(SceneCaptureComponent, SceneCaptureComponent->TextureTarget, ImageToTrack))
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Error capturing scene to track face landmarks");
		return false;
	}

	if (CVarMetaHumanDebugSaveFaceTrackingPNG.GetValueOnAnyThread())
	{
		// Save as PNG for debugging
		FString SavePath = FPaths::ProjectSavedDir() / TEXT("FaceTracking");
		IFileManager::Get().MakeDirectory(*SavePath, true);
		FString FileName = FString::Printf(TEXT("Capture_%s.png"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
		FString FullPath = SavePath / FileName;

		// Convert FColor array to PNG
		IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
		TSharedPtr<IImageWrapper> ImageWrapper = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);

		if (ImageWrapper.IsValid() && ImageWrapper->SetRaw(ImageToTrack.GetData(), ImageToTrack.Num() * sizeof(FColor), ImageSize.X, ImageSize.Y, ERGBFormat::BGRA, 8))
		{
			const TArray64<uint8>& CompressedData = ImageWrapper->GetCompressed(100);
			if (FFileHelper::SaveArrayToFile(CompressedData, *FullPath))
			{
				UE_LOGF(LogMetaHumanCharacterEditor, Log, "Saved tracking capture PNG to: %ls", *FullPath);
			}
			else
			{
				UE_LOGF(LogMetaHumanCharacterEditor, Error, "Failed to save PNG file: %ls", *FullPath);
			}
		}
		else
		{
			UE_LOGF(LogMetaHumanCharacterEditor, Error, "Failed to create PNG image wrapper");
		}
	}

	// Track facial landmarks
	FFrameTrackingContourData TrackingContourData = LandmarkTracker->TrackImage(ImageToTrack, ImageSize.X, ImageSize.Y);

	if (!TrackingContourData.ContainsData())
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "Failed to track face landmarks from auto-framed image");
		return false;
	}

	TrackingContours = LandmarkTracker->GetTrackingContours(TrackingContourData);

	// Store camera info for conform
	FMinimalViewInfo ViewInfo;
	SceneCaptureComponent->GetCameraView(0.0f, ViewInfo);
	const float Aspect = (float)SceneCaptureComponent->TextureTarget->SizeX / (float)SceneCaptureComponent->TextureTarget->SizeY;
	ViewInfo.AspectRatio = Aspect;
	CapturedViewInfo = ViewInfo;
	CapturedMeshOffset = InMeshOffset;

	return true;
}

void UMeshTargetContourMechanic::GetTrackingResults(FMinimalViewInfo& OutViewInfo, FIntPoint& OutImageSize, TMap<FString, FTrackingPoints>& OutCurvePoints) const
{
	OutViewInfo = CapturedViewInfo;
	OutViewInfo.Location = OutViewInfo.Location - CapturedMeshOffset;

	const FVector2D ImageSize = GetImageSize();
	OutImageSize = FIntPoint(ImageSize.X, ImageSize.Y);

	for (const TPair<FString, TArray<FVector2D>>& TrackingContour : TrackingContours)
	{
		FTrackingPoints Points;
		Points.TrackingPoints = TrackingContour.Value;
		OutCurvePoints.Add(TrackingContour.Key, Points);
	}
}

FVector2D UMeshTargetContourMechanic::GetImageSize() const
{
	FVector2D ImageSize = FVector2D(DefaultTrackingImageWidth, DefaultTrackingImageHeight);
	const UMetaHumanCharacterEditorMeshImportTool* OwnerTool = Cast< UMetaHumanCharacterEditorMeshImportTool>(ParentTool.Get());
	if (OwnerTool && OwnerTool->OnGetTrackerImageSizeDelegate.IsBound())
	{
		ImageSize = OwnerTool->OnGetTrackerImageSizeDelegate.Execute();
	}

	return ImageSize;
}

void UMeshTargetContourMechanic::Set2DContourData(const FFrameTrackingContourData& InTrackingContourData)
{
	check(MeshTargetScene);

	Clear();

	TrackingContours = LandmarkTracker->GetTrackingContours(InTrackingContourData);
	ProjectTo3DPoints();	
}

void UMeshTargetContourMechanic::ProjectTo3DPoints()
{
	if (!SceneCaptureComponent)
	{
		return;
	}
		
	FMinimalViewInfo ViewInfo;
	SceneCaptureComponent->GetCameraView(0.0f, ViewInfo);
	const float Aspect = (float)SceneCaptureComponent->TextureTarget->SizeX / (float)SceneCaptureComponent->TextureTarget->SizeY;
	ViewInfo.AspectRatio = Aspect;
	
	CapturedViewInfo = ViewInfo;
	
	FMatrix ViewMatrix, ProjectionMatrix, ViewProjectionMatrix;
	UGameplayStatics::GetViewProjectionMatrix(ViewInfo, ViewMatrix, ProjectionMatrix, ViewProjectionMatrix);
	FMatrix InvViewProjMatrix = ViewProjectionMatrix.Inverse();
	
	for (TPair<FString, TArray<FVector2D>> TrackingContour : TrackingContours)
	{
		const FString& CurveName = TrackingContour.Key;
		const TArray<FVector2D>& DensePoints = TrackingContour.Value;
		
		TArray<FVector> TrackingContour3D;
		for (const FVector2D& ContourPoint : DensePoints)
		{
			FVector Origin, Dir;
			{
				const float NormalizedX = ContourPoint.X / ((float)SceneCaptureComponent->TextureTarget->SizeX);
				const float NormalizedY = ContourPoint.Y / ((float)SceneCaptureComponent->TextureTarget->SizeY);
				const float ScreenSpaceX = (NormalizedX - 0.5f) * 2.0f;
				const float ScreenSpaceY = ((1.0f - NormalizedY) - 0.5f) * 2.0f;
				const FVector4 RayStartProjectionSpace = FVector4(ScreenSpaceX, ScreenSpaceY, 1.0f, 1.0f);
				const FVector4 RayEndProjectionSpace = FVector4(ScreenSpaceX, ScreenSpaceY, 0.01f, 1.0f);
				const FVector4 HGRayStartWorldSpace = InvViewProjMatrix.TransformFVector4(RayStartProjectionSpace);
				const FVector4 HGRayEndWorldSpace = InvViewProjMatrix.TransformFVector4(RayEndProjectionSpace);
				FVector RayStartWorldSpace(HGRayStartWorldSpace.X, HGRayStartWorldSpace.Y, HGRayStartWorldSpace.Z);
				FVector RayEndWorldSpace(HGRayEndWorldSpace.X, HGRayEndWorldSpace.Y, HGRayEndWorldSpace.Z);
				if (HGRayStartWorldSpace.W != 0.0f)
				{
					RayStartWorldSpace /= HGRayStartWorldSpace.W;
				}
				if (HGRayEndWorldSpace.W != 0.0f)
				{
					RayEndWorldSpace /= HGRayEndWorldSpace.W;
				}
				const FVector RayDirWorldSpace = (RayEndWorldSpace - RayStartWorldSpace).GetSafeNormal();
				Origin = RayStartWorldSpace;
				Dir = RayDirWorldSpace;
			}
			
			bool bProjectOnPlane = true;
			if (bProjectOnPlane)
			{
				const FVector ViewDir    = ViewInfo.Rotation.Vector();
				const FVector PlanePoint = ViewInfo.Location + ViewDir * 10.f;
				FPlane DrawingPlane(PlanePoint, ViewDir);
				
				const FVector WorldPointPlane = FMath::RayPlaneIntersection(Origin, Dir, DrawingPlane);
				FVector ComponentPos = TargetComponentTransform.Inverse().TransformPosition(WorldPointPlane);
				TrackingContour3D.Add(ComponentPos);
			}
			else
			{
				FRay ContourPointRay(Origin, Dir);
				
				constexpr bool bTestTarget = true;
				constexpr bool bTestChar = false;
				constexpr bool bSelectVertexId = false;
				FMetaHumanTargetHitResult HitTestResult;
				if (MeshTargetScene->HitTestMesh(ContourPointRay, bTestTarget, bTestChar, bSelectVertexId, HitTestResult))
				{
					FVector ComponentPos = TargetComponentTransform.Inverse().TransformPosition(HitTestResult.HitResult.Location);
					TrackingContour3D.Add(ComponentPos);
				}
			}
		}

		if (!TrackingContour3D.IsEmpty() && SplinesActor)
		{
			TrackingContours3D.Add(CurveName, TrackingContour3D);		

			TObjectPtr<USplineComponent> SplineComponent = NewObject<USplineComponent>(SplinesActor);
			SplineComponent->SetupAttachment(SplinesActor->GetRootComponent());
			SplineComponent->RegisterComponent();
		
			SplineComponent->ClearSplinePoints(false);
		
			TArray<FVector> WorldPoints;
			WorldPoints.SetNumUninitialized(TrackingContour3D.Num());
			for (int i = 0; i < TrackingContour3D.Num(); i++)
			{
				WorldPoints[i] = TargetComponentTransform.TransformPosition(TrackingContour3D[i]);
			}			
		
			SplineComponent->SetSplinePoints(WorldPoints, ESplineCoordinateSpace::World);
			SplineComponent->UpdateSpline();
			ContourSplines.Add(CurveName, SplineComponent);

		}
	}
}

void UMeshTargetContourMechanic::Clear()
{
	TrackingContours.Empty();
	TrackingContours3D.Empty();
	for (TPair<FString, TObjectPtr<USplineComponent>>& ContourSpline: ContourSplines)
	{
		USplineComponent* Spline = ContourSpline.Value;
		if (Spline)
		{
			Spline->UnregisterComponent();
			Spline->DestroyComponent();
		}
	}
	ContourSplines.Empty();
}

void UMeshTargetContourMechanic::UpdateComponentTransform()
{
	if (MeshTargetScene)
	{
		TargetComponentTransform = MeshTargetScene->IsUsingCharacterParts() ? MeshTargetScene->GetHeadComponentTransform() : MeshTargetScene->GetBodyComponentTransform();	
	}
	
	for (const TPair<FString, TArray<FVector>>& TrackingContour3D : TrackingContours3D)
	{
		const FString& CurveName = TrackingContour3D.Key;
		if (ContourSplines.Contains(CurveName))
		{
			TArray<FVector> WorldPoints;
			WorldPoints.SetNumUninitialized(TrackingContour3D.Value.Num());
			for (int i = 0; i < TrackingContour3D.Value.Num(); i++)
			{
				WorldPoints[i] = TargetComponentTransform.TransformPosition(TrackingContour3D.Value[i]);
			}			
			
			USplineComponent* SplineComponent = ContourSplines[CurveName];
			SplineComponent->SetSplinePoints(WorldPoints, ESplineCoordinateSpace::World);
			SplineComponent->UpdateSpline();
		}
	}
}

void UMeshTargetContourMechanic::Render(IToolsContextRenderAPI* InRenderAPI)
{
	Super::Render(InRenderAPI);

	// Check camera moved
	FViewCameraState ViewCameraState = InRenderAPI->GetCameraState();
	if (!CapturedViewInfo.Location.Equals(ViewCameraState.Position))
	{
		return;
	}

	if(!CapturedViewInfo.Rotation.Quaternion().Equals(ViewCameraState.Orientation))
	{
		return;
	}

	if (FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface())
	{
		bool bRender3DSplines = true;
		bool bRender3DPoints = false;
		if (bRender3DSplines)
		{
			for (const TPair<FString, TObjectPtr<USplineComponent>>& ContourSpline: ContourSplines)
			{
				int32 NumPoints = ContourSpline.Value->GetNumberOfSplinePoints();
				if (NumPoints > 1)
				{
					// Draw as polyline samples along the spline (more stable than point-to-point for curves).
					// Increase samples for smoother curves.
					constexpr int32 SamplesPerSegment = 16;

					const float SplineLen = ContourSpline.Value->GetSplineLength();
					if (SplineLen <= KINDA_SMALL_NUMBER)
						continue;

					const int32 TotalSamples = FMath::Max(2, (NumPoints - 1) * SamplesPerSegment + 1);

					FVector Prev = ContourSpline.Value->GetLocationAtDistanceAlongSpline(0.f, ESplineCoordinateSpace::World);
			
					for (int32 i = 1; i < TotalSamples; ++i)
					{
						const float T = (float)i / (float)(TotalSamples - 1);
						const float D = T * SplineLen;

						const FVector Curr = ContourSpline.Value->GetLocationAtDistanceAlongSpline(D, ESplineCoordinateSpace::World);

						// Thickness is in screen space for PDI lines; keep it modest.
						//PDI->DrawLine(Prev, Curr, FLinearColor::Transparent, SDPG_Foreground, /*Thickness=*/0.0f);

						Prev = Curr;
					}
				}
			}
		}
		else if (bRender3DPoints)
		{
			for (const TPair<FString, TArray<FVector>>& TrackingContour : TrackingContours3D)
			{
				for (const FVector& Point : TrackingContour.Value)
				{
					//PDI->DrawPoint(Point, FLinearColor::Transparent, 1.0f, SDPG_Foreground);
				}
			}
		}
	}
}

FBox UMeshTargetContourMechanic::CalculateHeadBounds() const
{
	if (!MeshTargetScene)
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Error, "MeshTargetScene is invalid!");
		return FBox(ForceInit);
	}

	bool bUsingParts = MeshTargetScene->IsUsingCharacterParts();

	// If using separate body and head, just get the head mesh
	if (bUsingParts)
	{
		UDynamicMeshComponent* HeadComponent = MeshTargetScene->GetHeadDynamicMeshComponent();

		if (!HeadComponent)
		{
			UE_LOGF(LogMetaHumanCharacterEditor, Error, "HeadDynamicMeshComponent needed for calculating head bounds is invalid!");
			return FBox(ForceInit);
		}

		FBoxSphereBounds HeadBounds = HeadComponent->Bounds;

		FBox ResultBox = HeadBounds.GetBox();

		return ResultBox;
	}
	else
	{
		// If using combined mesh, we have to calculate where the head is and we get body mesh only ( which is combined mesh ) 
		UDynamicMeshComponent* BodyComponent = MeshTargetScene->GetBodyDynamicMeshComponent();

		if (!BodyComponent)
		{
			UE_LOGF(LogMetaHumanCharacterEditor, Error, "BodyDynamicMeshComponent needed for calculating head bounds is invalid!");
			return FBox(ForceInit);
		}

		FBox CombinedMeshBounds = BodyComponent->Bounds.GetBox();

		if (!CombinedMeshBounds.IsValid)
		{
			UE_LOGF(LogMetaHumanCharacterEditor, Error, "Getting combined mesh bounds failed!");
			return FBox(ForceInit);
		}

		float MeshHeight = CombinedMeshBounds.Max.Z - CombinedMeshBounds.Min.Z;
		// We get approximate here that the head is about 15% of the combined mesh
		float HeadStartZ = CombinedMeshBounds.Max.Z - (MeshHeight * 0.15f);

		FVector HeadMin = FVector( CombinedMeshBounds.Min.X, CombinedMeshBounds.Min.Y, HeadStartZ);
		FVector HeadMax = CombinedMeshBounds.Max;

		FBox HeadBounds(HeadMin, HeadMax);

		FVector HeadCenter = HeadBounds.GetCenter();
		FVector HeadExtent = HeadBounds.GetExtent();

		// Tightening the head bound box horizontally because of torso or shoulders 
		HeadExtent.X *= 0.6f;
		HeadExtent.Y *= 0.6f;

		// Tightening the bounds for the head
		HeadBounds = FBox(HeadCenter - HeadExtent, HeadCenter + HeadExtent);

		return HeadBounds;
	}
}

#undef LOCTEXT_NAMESPACE
