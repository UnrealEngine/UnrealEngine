// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "SceneViewExtension.h"
#include "UObject/Object.h"

#include "HoldoutCompositePassBase.generated.h"

class AHoldoutComposite;
class FRDGBuilder;
class FSceneView;
struct FScreenPassTexture;
struct FPostProcessMaterialInputs;
class IHoldoutCompositePassProxy;
class UHoldoutCompositePassBase;

/* Composite texture input type. */
UENUM()
enum class EHoldoutCompositePassInput : uint8
{
	/** Default input (usually scene color), or result of the previous pass. */
	Default,
	/** Texture from the built-in separate composite custom render pass of the specified primitives. */
	CompositeRenderPass,
	/** Direct composite texture, usually a media texture. */
	CompositeTexture
};

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
			/** Internal render-thread struct for rendering work per frame. */
			struct FRenderWork final
			{
				/** Constructor. */
				FRenderWork();

				/** Default frame work. */
				static const FRenderWork& GetDefault();

				/** Add input (pre) processing work. */
				void AddCompositeProcessing(EHoldoutCompositePassInput InputType, TArrayView<TObjectPtr<UHoldoutCompositePassBase>> InPasses);

				/** Add post-processing work. */
				void AddPostProcessing(ISceneViewExtension::EPostProcessingPass InLocation, TArrayView<TObjectPtr<UHoldoutCompositePassBase>> InPasses);

				/** Input (pre) processing passes. */
				TArray<TPair<EHoldoutCompositePassInput, TArray<const IHoldoutCompositePassProxy*>>> InputProcessing;

				/** Post-processing passes at the specified locations. */
				TSortedMap<ISceneViewExtension::EPostProcessingPass, TArray<const IHoldoutCompositePassProxy*>> FramePasses;

			private:
				/** Proxy allocator. */
				TUniquePtr<FSceneRenderingBulkObjectAllocator> FrameAllocator;

				/** Convenience function for pass registration. */
				void RegisterPasses(TArrayView<TObjectPtr<UHoldoutCompositePassBase>> InPasses, TArray<const IHoldoutCompositePassProxy*>& OutProxies);
			};
		}
	}
}

/** Render-thread pass proxy. */
class HOLDOUTCOMPOSITE_API IHoldoutCompositePassProxy
{
public:
	/** Constructor. */
	IHoldoutCompositePassProxy(EHoldoutCompositePassInput Input0)
		: InputTypes({ Input0 })
	{ };

	/* Virtual destructor in case deletion is done on interface pointers. */
	virtual ~IHoldoutCompositePassProxy() { };

	/* Render-thread add pass method to override. */
	virtual FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const = 0;

	/* Number of inputs used by the pass. */
	int32 GetNumInputs() const { return InputTypes.Num(); }

	/* Number of inputs used by the pass. */
	EHoldoutCompositePassInput GetPassInput(int32 Index) const { return (Index < GetNumInputs()) ? InputTypes[Index] : EHoldoutCompositePassInput::Default; };

protected:
	/* List of pass input types. */
	TArray<EHoldoutCompositePassInput> InputTypes;
};

/* Base class for defining a pass object, and its associated render proxy. */
UCLASS(Abstract)
class HOLDOUTCOMPOSITE_API UHoldoutCompositePassBase : public UObject
{
	GENERATED_BODY()

public:
	/** Constructor. */
	UHoldoutCompositePassBase(const FObjectInitializer& ObjectInitializer);
	/** Desstructor. */
	virtual ~UHoldoutCompositePassBase();

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const;

	/* Set editor-only state to track whether inputs can be edited. */
	void SetCanEditInput(bool bInEdit);
#endif

	/** Getter function to override, returning pass proxies to be passed to the render thread. (Proxy objects should be allocated from the provided allocator.) */
	virtual bool GetProxy(FSceneRenderingBulkObjectAllocator& InFrameAllocator, IHoldoutCompositePassProxy*& OutProxy) const { return false; };

	/* Whether or not the holdout composite is active. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (DisplayPriority = "100"))
	bool bIsEnabled = true;

	/* First pass input type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (DisplayAfter = "bIsEnabled", GetRestrictedEnumValues = "GetRestrictedInputs"))
	EHoldoutCompositePassInput Input0 = EHoldoutCompositePassInput::Default;

protected:
#if WITH_EDITOR
	/* Convenience function for restricting composite texture from inputs if it is not present. */
	UFUNCTION()
	TArray<FString> GetRestrictedInputs() const;

	/* Editor-only state to track whether inputs can be edited. */
	bool bCanEditInput = true;
#endif

	/** Cached pointer to owning actor */
	const AHoldoutComposite* OwnerPrivate;
};

