// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "SceneViewExtension.h"
#include "Misc/Optional.h"
#include "Containers/Array.h"

class FRDGBuilder;
struct FRDGTextureDesc;
class FSceneView;
struct FScreenPassTexture;
struct FScreenPassRenderTarget;
struct FPostProcessMaterialInputs;
class FCompositeCorePassProxy;

namespace UE
{
	namespace CompositeCore
	{
		/* Type used to identify passes, textures or built-in renderer sources/targets. */
		using ResourceId = uint32;
		/* Built-in custom render pass identifier. */
		static constexpr ResourceId BUILT_IN_CRP_ID = 1;
		/* Built-in empty/black identifier. */
		static constexpr ResourceId BUILT_IN_EMPTY_ID = 2;
		/* First identifier of the external texture inputs, see ExternalInputs on FPostRenderWork. */
		static constexpr ResourceId EXTERNAL_RANGE_START_ID = 100;

		/** Pass texture description.	*/
		struct FPassResourceDesc
		{
			ResourceId Id			= 0;
			bool bInvertedAlpha		= false;
			bool bDistorted			= false;
		};

		/* Optional pass input override, from the otherwise default 0-4 post-processing inputs. */
		using FPassInput = TOptional<FPassResourceDesc>;
		/* Array of pass inputs. */
		using FPassInputArray = TArray<FPassInput>;

		/** Options to control the built-in custom render pass. */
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

			/* Array of user-defined external input texture overrides, where indices map to ResourceId. */
			TArray<const TWeakObjectPtr<UTexture>> ExternalInputs;

			/** Post-processing passes at the specified locations. */
			TSortedMap<ISceneViewExtension::EPostProcessingPass, TArray<const FCompositeCorePassProxy*>> FramePasses;

			/** Proxy allocator. */
			TUniquePtr<FSceneRenderingBulkObjectAllocator> FrameAllocator;
		};
	}
}

/** Render-thread pass proxy. */
class COMPOSITECORE_API FCompositeCorePassProxy
{
public:

	/** Default constructor. */
	FCompositeCorePassProxy() = default;

	/** Constructor. */
	FCompositeCorePassProxy(UE::CompositeCore::FPassInputArray InPassInputs)
		: PassInputs(MoveTemp(InPassInputs))
	{ }

	/* Virtual destructor */
	virtual ~FCompositeCorePassProxy() { };

	/* Render-thread add pass method to override. */
	virtual FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, const FIntRect& OutputViewRect, ISceneViewExtension::EPostProcessingPass InLocation) const = 0;

	/* Number of inputs used by the pass. */
	int32 GetNumInputs() const
	{
		return PassInputs.Num();
	}

	/* Number of inputs used by the pass. */
	const UE::CompositeCore::FPassInput& GetPassInput(int32 InputIndex) const
	{
		return PassInputs[InputIndex];
	}

	/* Return sub-passes per input index. */
	const TArray<const FCompositeCorePassProxy*>* GetSubPasses(int32 InputIndex) const
	{
		return SubPasses.Find(InputIndex);
	}

	/* Add sub-passes per input index. */
	void AddSubPasses(int32 InputIndex, TArray<const FCompositeCorePassProxy*> InSubPasses)
	{
		SubPasses.Emplace(InputIndex, MoveTemp(InSubPasses));
	}

	/* Convenience function to create an output render target with the specified resolution. */
	static FScreenPassRenderTarget CreateOutputRenderTarget(FRDGBuilder& GraphBuilder,
		const FSceneView& InView, const FIntRect& OutputViewRect, FRDGTextureDesc OutputDesc, const TCHAR* InName);

protected:

	/* List of pass input types. */
	UE::CompositeCore::FPassInputArray PassInputs;

	/* Map of sub-passes per input index. */
	TSortedMap<int32, TArray<const FCompositeCorePassProxy*>> SubPasses;
};

