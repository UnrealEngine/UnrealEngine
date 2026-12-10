// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/PlacementSubsystem.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Containers/Map.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Factories/AssetFactoryInterface.h"
#include "HAL/PlatformCrt.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Misc/CoreDelegates.h"
#include "PixelFormat.h"
#include "TextureResource.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlacementSubsystem)

class FSubsystemCollectionBase;

void UPlacementSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	FCoreDelegates::GetOnPostEngineInit().AddUObject(this, &UPlacementSubsystem::RegisterPlacementFactories);
	FCoreDelegates::OnEnginePreExit.AddUObject(this, &UPlacementSubsystem::UnregisterPlacementFactories);
}

void UPlacementSubsystem::Deinitialize()
{
	PlacementRestrictions.Reset();
	FCoreDelegates::OnEnginePreExit.RemoveAll(this);
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
}

TArray<FTypedElementHandle> UPlacementSubsystem::PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions)
{
	return PlaceAssets(MakeArrayView( {InPlacementInfo} ), InPlacementOptions);
}

TArray<FTypedElementHandle> UPlacementSubsystem::PlaceAssets(TArrayView<const FAssetPlacementInfo> InPlacementInfos, const FPlacementOptions& InPlacementOptions)
{
	TGuardValue<bool> bShouldCreatePreviewElements(bIsCreatingPreviewElements, InPlacementOptions.bIsCreatingPreviewElements);
	TMap<IAssetFactoryInterface*, TArray<FTypedElementHandle>> PlacedElementsByFactory;

	for (const FAssetPlacementInfo& PlacementInfo : InPlacementInfos)
	{
		const FAssetData& AssetData = PlacementInfo.AssetToPlace;
		TScriptInterface<IAssetFactoryInterface> FactoryInterface = PlacementInfo.FactoryOverride;
		if (!FactoryInterface)
		{
			FactoryInterface = FindAssetFactoryFromAssetData(AssetData);
		}

		if (!FactoryInterface || !FactoryInterface->CanPlaceElementsFromAssetData(AssetData))
		{
			continue;
		}

		if (!PlacedElementsByFactory.Contains(&*FactoryInterface))
		{
			FactoryInterface->BeginPlacement(InPlacementOptions);
			PlacedElementsByFactory.Add(&*FactoryInterface);
		}

		FAssetPlacementInfo AdjustedPlacementInfo = PlacementInfo;
		if (!FactoryInterface->PrePlaceAsset(AdjustedPlacementInfo, InPlacementOptions))
		{
			continue;
		}

		TArray<FTypedElementHandle> PlacedHandles = FactoryInterface->PlaceAsset(AdjustedPlacementInfo, InPlacementOptions);
		if (PlacedHandles.Num())
		{
			FactoryInterface->PostPlaceAsset(PlacedHandles, PlacementInfo, InPlacementOptions);
			PlacedElementsByFactory[&*FactoryInterface].Append(MoveTemp(PlacedHandles));
		}
	}

	TArray<FTypedElementHandle> PlacedElements;
	for (TMap<IAssetFactoryInterface*, TArray<FTypedElementHandle>>::ElementType& FactoryAndPlacedElementsPair : PlacedElementsByFactory)
	{
		FactoryAndPlacedElementsPair.Key->EndPlacement(FactoryAndPlacedElementsPair.Value, InPlacementOptions);
		PlacedElements.Append(MoveTemp(FactoryAndPlacedElementsPair.Value));
	}

	return PlacedElements;
}

TScriptInterface<IAssetFactoryInterface> UPlacementSubsystem::FindAssetFactoryFromAssetData(const FAssetData& InAssetData)
{
	for (const TScriptInterface<IAssetFactoryInterface>& AssetFactory : AssetFactories)
	{
		if (AssetFactory && AssetFactory->CanPlaceElementsFromAssetData(InAssetData))
		{
			return AssetFactory;
		}
	}

	return nullptr;
}

bool UPlacementSubsystem::IsCreatingPreviewElements() const
{
	return bIsCreatingPreviewElements;
}

FSimpleMulticastDelegate& UPlacementSubsystem::OnPlacementFactoriesRegistered()
{
	return PlacementFactoriesRegistered;
}

void UPlacementSubsystem::RegisterPlacementRestriction(FName Owner, FPlacementRestriction Restriction)
{
	PlacementRestrictions.Add(Owner, MoveTemp(Restriction));
}

void UPlacementSubsystem::UnregisterPlacementRestriction(FName Owner)
{
	PlacementRestrictions.Remove(Owner);
}

bool UPlacementSubsystem::PassesPlacementRestrictions(const FAssetData& AssetData, const UObject* Factory, FText* OutReason) const
{
	for (const TPair<FName, FPlacementRestriction>& Pair : PlacementRestrictions)
	{
		FText Reason;
		if (Pair.Value.IsBound() && !Pair.Value.Execute(AssetData, Factory, Reason))
		{
			if (OutReason)
			{
				*OutReason = MoveTemp(Reason);
			}
			return false;
		}
	}
	return true;
}

void UPlacementSubsystem::RegisterPlacementFactories()
{
	for (TObjectIterator<UClass> ObjectIt; ObjectIt; ++ObjectIt)
	{
		UClass* TestClass = *ObjectIt;
		if (TestClass->ImplementsInterface(UAssetFactoryInterface::StaticClass()))
		{
			if (!TestClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
			{
				TScriptInterface<IAssetFactoryInterface> NewFactory = NewObject<UObject>(this, TestClass);
				AssetFactories.Add(NewFactory);
			}
		}
	}

	PlacementFactoriesRegistered.Broadcast();
}

// Deprecated in 5.4. This function is a mistake because the user is not expected to pass in a 
// UClass that identifies a subclass of a UClass- they are expected to pass in a UClass that
// identifies their factory (which does not derive from UClass). TSubclassOf does not do any
// verification when it is created, it will just give false in the if statement and the function
// will return nullptr.
TScriptInterface<IAssetFactoryInterface> UPlacementSubsystem::GetAssetFactoryFromFactoryClass(TSubclassOf<UClass> InFactoryInterfaceClass) const
{
	if (InFactoryInterfaceClass)
	{
		for (const TScriptInterface<IAssetFactoryInterface>& AssetFactory : AssetFactories)
		{
			if (AssetFactory.GetObject()->IsA(InFactoryInterfaceClass))
			{
				return AssetFactory;
			}
		}
	}

	return nullptr;
}

TScriptInterface<IAssetFactoryInterface> UPlacementSubsystem::GetAssetFactoryFromFactoryClass(UClass* InFactoryInterfaceClass) const
{
	if (InFactoryInterfaceClass)
	{
		for (const TScriptInterface<IAssetFactoryInterface>& AssetFactory : AssetFactories)
		{
			if (AssetFactory.GetObject()->IsA(InFactoryInterfaceClass))
			{
				return AssetFactory;
			}
		}
	}

	return nullptr;
}

void UPlacementSubsystem::RegisterAssetFactory(TScriptInterface<IAssetFactoryInterface> AssetFactory)
{
	AssetFactories.Add(AssetFactory);
}

void UPlacementSubsystem::UnregisterAssetFactory(TScriptInterface<IAssetFactoryInterface> AssetFactory)
{
	AssetFactories.Remove(AssetFactory);
}

void UPlacementSubsystem::UnregisterPlacementFactories()
{
	AssetFactories.Empty();
}

UE::Positioning::FDepthCapture::FDepthCapture(TArray<float> InDepthBuffer, FIntPoint InBufferDimensions,
	const FVector& InCameraLocation, const FRotator& InCameraRotation, float InFOVDegrees)
	: DepthBuffer(MoveTemp(InDepthBuffer))
	, BufferDimensions(InBufferDimensions)
	, CapturedCameraLocation(InCameraLocation)
	, CapturedCameraRotation(InCameraRotation)
	, CapturedFOVDegrees(InFOVDegrees)
{
	Status = DepthBuffer.Num() > 0 ? EStatus::Ready : EStatus::Failed;
}

UE::Positioning::FDepthCapture::FDepthCapture(const FVector& InCameraLocation, const FRotator& InCameraRotation, float InFOVDegrees)
	: CapturedCameraLocation(InCameraLocation)
	, CapturedCameraRotation(InCameraRotation)
	, CapturedFOVDegrees(InFOVDegrees)
{
}

bool UE::Positioning::FDepthCapture::MatchesCameraPose(const FVector& InCameraLocation, const FRotator& InCameraRotation, float InFOVDegrees) const
{
	constexpr double LocationToleranceSq = 0.01;
	constexpr double AngleToleranceDeg = 0.01;
	constexpr float FOVToleranceDeg = 0.01f;

	return FVector::DistSquared(CapturedCameraLocation, InCameraLocation) <= LocationToleranceSq
		&& CapturedCameraRotation.Equals(InCameraRotation, AngleToleranceDeg)
		&& FMath::IsNearlyEqual(CapturedFOVDegrees, InFOVDegrees, FOVToleranceDeg);
}

bool UE::Positioning::FDepthCapture::GetDepth(FVector2D ViewportUV, double& DepthOut) const
{
	if (Status != EStatus::Ready)
	{
		return false;
	}

	if (ViewportUV.X < 0.0 || ViewportUV.X > 1.0 || ViewportUV.Y < 0.0 || ViewportUV.Y > 1.0)
	{
		return false;
	}

	const int32 PixelX = FMath::Clamp(FMath::FloorToInt32(ViewportUV.X * BufferDimensions.X), 0, BufferDimensions.X - 1);
	const int32 PixelY = FMath::Clamp(FMath::FloorToInt32(ViewportUV.Y * BufferDimensions.Y), 0, BufferDimensions.Y - 1);
	const int32 SampleIndex = PixelY * BufferDimensions.X + PixelX;

	if (!ensure(DepthBuffer.IsValidIndex(SampleIndex)))
	{
		return false;
	}

	DepthOut = DepthBuffer[SampleIndex];

	// If depth is sufficiently large, consider that as nothing rendered, i.e. there is no depth. Currently
	//  the depth we read for an infinite far plane is 1/r.SceneDepthFudgeFactor, which is 1e13. We'll be
	//  a bit conservative in case that changes.
	constexpr double NoDepthSentinel = 1e7; // 100km
	return DepthOut < NoDepthSentinel;
}

TSharedPtr<UE::Positioning::FDepthCapture> UPlacementSubsystem::GetSynchronousDepthCapture(const FDepthCaptureParams& Params)
{
	UWorld* World = Params.World.Get();
	if (!World)
	{
		return nullptr;
	}

	// Clamp resolution to min of 1
	const FIntPoint Resolution(FMath::Max(Params.Resolution.X, 1), FMath::Max(Params.Resolution.Y, 1));

	if (!DepthCaptureRenderTarget)
	{
		DepthCaptureRenderTarget = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	}
	if (DepthCaptureRenderTarget->SizeX != Resolution.X || DepthCaptureRenderTarget->SizeY != Resolution.Y
		|| DepthCaptureRenderTarget->OverrideFormat != PF_R32_FLOAT)
	{
		DepthCaptureRenderTarget->InitCustomFormat(Resolution.X, Resolution.Y, PF_R32_FLOAT, /*bInForceLinearGamma=*/true);
	}

	if (!DepthCaptureComponent)
	{
		DepthCaptureComponent = NewObject<USceneCaptureComponent2D>(this, NAME_None, RF_Transient);
		DepthCaptureComponent->bCaptureEveryFrame = false;
		DepthCaptureComponent->bAlwaysPersistRenderingState = true;
		DepthCaptureComponent->bCaptureOnMovement = false;
		DepthCaptureComponent->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
	}
	DepthCaptureComponent->TextureTarget = DepthCaptureRenderTarget;
	DepthCaptureComponent->FOVAngle = Params.FOVDegrees;

	DepthCaptureComponent->SetAdditionalHiddenPrimitiveIds(Params.IgnorePrimitiveIds);

	DepthCaptureComponent->RegisterComponentWithWorld(World);
	DepthCaptureComponent->SetWorldLocationAndRotation(Params.CameraLocation, Params.CameraRotation);
	DepthCaptureComponent->CaptureScene();

	TArray<FLinearColor> CapturedPixels;
	FTextureRenderTargetResource* RenderTargetResource = DepthCaptureRenderTarget->GameThread_GetRenderTargetResource();
	const bool bReadSucceeded = RenderTargetResource && RenderTargetResource->ReadLinearColorPixels(CapturedPixels);

	// Unregister, but don't destroy so that we don't have to recreate it next time
	DepthCaptureComponent->UnregisterComponent();

	if (!bReadSucceeded || CapturedPixels.Num() != Resolution.X * Resolution.Y)
	{
		return nullptr;
	}

	TArray<float> DepthBuffer;
	DepthBuffer.Reserve(CapturedPixels.Num());
	for (const FLinearColor& Pixel : CapturedPixels)
	{
		DepthBuffer.Add(Pixel.R);
	}

	return MakeShared<UE::Positioning::FDepthCapture>(MoveTemp(DepthBuffer), Resolution,
		Params.CameraLocation, Params.CameraRotation, Params.FOVDegrees);
}
