// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "SceneViewExtension.h"
#include "UObject/Object.h"

#include "CompositeCorePassProxy.generated.h"

class FRDGBuilder;
class FSceneView;
struct FScreenPassTexture;
struct FPostProcessMaterialInputs;
class ICompositeCorePassProxy;

/* Composite texture input type. */
UENUM()
enum class ECompositeCorePassInput : uint8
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
	namespace CompositeCore
	{
		struct COMPOSITECORE_API FBuiltInRenderPassOptions final
		{
			/** Constructor. */
			FBuiltInRenderPassOptions();

			/* Custom user flags value used to alter materials in the composite render pass. */
			TOptional<int32> ViewUserFlagsOverride;

			/** Enables the development shader debug feature that routes the Base Color output to Emissive for the separate render. Non-shipping PC build only. */
			bool bEnableUnlitViewmode;

			/* Enables the dilation pass with size > 0 (currently only 1 is supported). */
			int32 OutputDilationSize;
		};

		/** Render-thread struct for render post-processing work per frame. */
		struct COMPOSITECORE_API FPostRenderWork final
		{
			/** Default frame work. */
			static const FPostRenderWork& GetDefault();

			/** Constructor. */
			FPostRenderWork();

			/** Input (pre) processing passes. */
			TArray<TPair<ECompositeCorePassInput, TArray<const ICompositeCorePassProxy*>>> InputProcessing;

			/** Post-processing passes at the specified locations. */
			TSortedMap<ISceneViewExtension::EPostProcessingPass, TArray<const ICompositeCorePassProxy*>> FramePasses;

			/** Proxy allocator. */
			TUniquePtr<FSceneRenderingBulkObjectAllocator> FrameAllocator;
		};
	}
}

/** Render-thread pass proxy. */
class COMPOSITECORE_API ICompositeCorePassProxy
{
public:
	/** Constructor. */
	ICompositeCorePassProxy(ECompositeCorePassInput Input0)
		: InputTypes({ Input0 })
	{ };

	/* Virtual destructor in case deletion is done on interface pointers. */
	virtual ~ICompositeCorePassProxy() { };

	/* Render-thread add pass method to override. */
	virtual FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const = 0;

	/* Number of inputs used by the pass. */
	int32 GetNumInputs() const { return InputTypes.Num(); }

	/* Number of inputs used by the pass. */
	ECompositeCorePassInput GetPassInput(int32 Index) const { return (Index < GetNumInputs()) ? InputTypes[Index] : ECompositeCorePassInput::Default; };

protected:
	/* List of pass input types. */
	TArray<ECompositeCorePassInput> InputTypes;
};

