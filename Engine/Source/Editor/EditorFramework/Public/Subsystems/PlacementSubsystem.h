// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "EditorSubsystem.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Misc/Guid.h"
#include "PrimitiveComponentId.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PlacementSubsystem.generated.h"

#define UE_API EDITORFRAMEWORK_API

class FSubsystemCollectionBase;
class IAssetFactoryInterface;
class UAssetFactoryInterface;
class UClass;
class UInstancedPlacemenClientSettings;
class ULevel;
class UObject;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UWorld;
struct FTypedElementHandle;

namespace UE::Positioning
{
	/** Result of a depth capture request, which can be queried for depth. */
	class UE_EXPERIMENTAL(6.0, "This may change or be removed") FDepthCapture
	{
	public:
		enum class EStatus : uint8
		{
			Ready,
			Failed,

			//~ For async captures, not yet used
			Pending,
		};

		FDepthCapture() = default;
		/**
		 * Constructor used for a successful depth capture
		 */
		UE_API FDepthCapture(TArray<float> InDepthBuffer, FIntPoint InBufferDimensions,
			const FVector& InCameraLocation, const FRotator& InCameraRotation, float InFOVDegrees);
		/**
		 * Constructor used for a failed depth capture where we still want to store the view information so we
		 *  know what not to retry.
		 */
		UE_API FDepthCapture(const FVector& InCameraLocation, const FRotator& InCameraRotation, float InFOVDegrees);

		EStatus GetStatus() const { return Status; }

		/**
		 * ViewportUV is in [0,1] relative to the captured resolution. Returns false if out of range, 
		 *  the capture isn't Ready, or nothing was rendered at that pixel.
		 */
		UE_API bool GetDepth(FVector2D ViewportUV, double& DepthOut) const;

		/**
		 * Returns true if this capture was rendered from (essentially) the given camera pose.
		 */
		UE_API bool MatchesCameraPose(const FVector& InCameraLocation, const FRotator& InCameraRotation, float InFOVDegrees) const;

	private:
		TArray<float> DepthBuffer;
		FIntPoint BufferDimensions = FIntPoint::ZeroValue;
		EStatus Status = EStatus::Failed;
		FVector CapturedCameraLocation = FVector::ZeroVector;
		FRotator CapturedCameraRotation = FRotator::ZeroRotator;
		float CapturedFOVDegrees = 0.f;
	};
}

USTRUCT()
struct FAssetPlacementInfo
{
	GENERATED_BODY()

	// The asset data which should be placed.
	UPROPERTY()
	FAssetData AssetToPlace;

	// If set, will override the name on placed elements instead of factory defined defaults.
	UPROPERTY()
	FName NameOverride;

	// If set, the factory will attempt to place inside the given level. World partitioning may ultimately override this preference.
	UPROPERTY()
	TWeakObjectPtr<ULevel> PreferredLevel;

	// The finalized transform where the factory should be place the asset. This should include any location snapping or other considerations from viewports or editor settings.
	UPROPERTY()
	FTransform FinalizedTransform;

	// If set, will use the given factory to place the asset, instead of allowing the placement subsystem to determine which factory to use.
	UPROPERTY()
	TScriptInterface<IAssetFactoryInterface> FactoryOverride;

	/**
	 * The Guid which corresponds to the item that should be placed.
	 * If unset, the asset package's persistent guid will be used.
	 * Factories should use this to tie any decomposed assets together. For example, the ItemGuid would correspond to the client in an AISMPartitionActor for tracking all static meshes which make up a decomposed actor.
	 */
	UPROPERTY()
	FGuid ItemGuid;

	UPROPERTY()
	TObjectPtr<UInstancedPlacemenClientSettings> SettingsObject = nullptr;
};

USTRUCT()
struct FPlacementOptions
{
	GENERATED_BODY()
	
	/**
	 * The guid to use by factories for instanced placement. If unset, factories will not use instanced placement.
	 * This is used to reduce contention within one file per actor within a partition.
	 */
	UPROPERTY()
	FGuid InstancedPlacementGridGuid;

	// If true, asset factory implementations should prefer a batch placement algorithm (like duplicating an object) over a single placement algorithm.
	UPROPERTY()
	bool bPreferBatchPlacement = true;

	// If true, creates transient preview elements, which are transient and not saved to a level.
	UPROPERTY()
	bool bIsCreatingPreviewElements = false;
};

UCLASS(MinimalAPI, Transient)
class UPlacementSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	// USubsystem Interface
	UE_API void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API void Deinitialize() override;
	/** Initialize needs neither the module's startup (it has none) nor editor UI */
	virtual bool SupportsCreationOnDemand() const override { return true; }
	// End USubsystem Interface

	/**
	 * Places a single asset based on the given FAssetPlacementInfo and FPlacementOptions.
	 * @returns an array of FTypedElementHandles corresponding to any successfully placed elements.
	 */
	UE_API TArray<FTypedElementHandle> PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions);

	/**
	 * Places multiple assets based on the given FAssetPlacementInfos and FPlacementOptions.
	 * @returns an array of FTypedElementHandles corresponding to any successfully placed elements.
	 */
	UE_API TArray<FTypedElementHandle> PlaceAssets(TArrayView<const FAssetPlacementInfo> InPlacementInfos, const FPlacementOptions& InPlacementOptions);

	/**
	 * Finds a registered AssetFactory for the given FAssetData.
	 * @returns the first found factory, or nullptr if no valid factory is found.
	 */
	UE_API TScriptInterface<IAssetFactoryInterface> FindAssetFactoryFromAssetData(const FAssetData& InAssetData);

	/**
	 * Determines if the placement system is currently placing preview elements.
	 * @returns true if the current PlaceAssets call is creating preview elements.
	 */
	UE_API bool IsCreatingPreviewElements() const;

	UE_API FSimpleMulticastDelegate& OnPlacementFactoriesRegistered();

	UE_API TScriptInterface<IAssetFactoryInterface> GetAssetFactoryFromFactoryClass(UClass* InFactoryInterfaceClass) const;

	UE_DEPRECATED(5.4, "This overload never worked as intended. Use the UClass* overload instead.")
	UE_API TScriptInterface<IAssetFactoryInterface> GetAssetFactoryFromFactoryClass(TSubclassOf<UClass> InFactoryInterfaceClass) const;
	
	UE_API void RegisterAssetFactory(TScriptInterface<IAssetFactoryInterface> AssetFactory);

	UE_API void UnregisterAssetFactory(TScriptInterface<IAssetFactoryInterface> AssetFactory);

	/**
	 * Returns false to reject placing AssetData in a level; OutReason is shown to the user.
	 * Factory is the factory that will place it, or null if it is not known yet.
	 */
	DECLARE_DELEGATE_RetVal_ThreeParams(bool, FPlacementRestriction, const FAssetData& /*AssetData*/, const UObject* /*Factory*/, FText& /*OutReason*/);

	/**
	 * Replaces any restriction already registered for Owner.
	 * PlaceAssets does not ask the restrictions: the paths that let a user place an asset do, before they place it.
	 */
	UE_API void RegisterPlacementRestriction(FName Owner, FPlacementRestriction Restriction);

	UE_API void UnregisterPlacementRestriction(FName Owner);

	/** False if any registered restriction rejects the placement. OutReason is only written then. */
	UE_API bool PassesPlacementRestrictions(const FAssetData& AssetData, const UObject* Factory = nullptr, FText* OutReason = nullptr) const;

	struct UE_EXPERIMENTAL(6.0, "This may change or be removed") FDepthCaptureParams
	{
		TWeakObjectPtr<UWorld> World;
		FVector CameraLocation = FVector::ZeroVector;
		FRotator CameraRotation = FRotator::ZeroRotator;
		float FOVDegrees = 90.f;
		FIntPoint Resolution = FIntPoint(320, 180);

		/**
		 * Primitives to exclude, identified by FPrimitiveComponentId rather than by AActor/UPrimitiveComponent
		 * pointer, e.g. gathered via ITypedElementWorldInterface::GetPrimitiveIdsToIgnore.
		 */
		TSet<FPrimitiveComponentId> IgnorePrimitiveIds;
	};

	/**
	 * Renders scene depth synchronously, e.g. to use as a fallback for placement when physics is
	 *  not queryable.
	 */
	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UE_EXPERIMENTAL(6.0, "This may change or be removed")
	UE_API TSharedPtr<UE::Positioning::FDepthCapture> GetSynchronousDepthCapture(const FDepthCaptureParams& Params);
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

private:
	UE_API void RegisterPlacementFactories();
	UE_API void UnregisterPlacementFactories();

	UPROPERTY()
	TArray<TScriptInterface<IAssetFactoryInterface>> AssetFactories;

	FSimpleMulticastDelegate PlacementFactoriesRegistered;

	TMap<FName, FPlacementRestriction> PlacementRestrictions;

	bool bIsCreatingPreviewElements = false;

	UPROPERTY(Transient)
	TObjectPtr<USceneCaptureComponent2D> DepthCaptureComponent;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> DepthCaptureRenderTarget;
};

#undef UE_API
