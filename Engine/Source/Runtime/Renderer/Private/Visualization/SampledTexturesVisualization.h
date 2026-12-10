// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "DebugViewModeParameters.h"
#include "UObject/NameTypes.h"

class FMaterial;
class FMaterialRenderProxy;
class FRDGBuilder;
class FSceneRenderer;
class FSceneViewFamily;
class FViewInfo;
struct FInstancedStruct;
struct FSampledTexturesPick;
struct FScreenPassRenderTarget;
struct FScreenPassTexture;
enum class EDisplayColorEncoding : uint8;

namespace UE::Renderer::Requests
{
	struct FResponseBuilder;
}

namespace UE::Renderer::DebugViewModes::Private
{
	struct FEndpointMode;
	struct FDebugViewPassOutputs;
}

/** DVSM_SampledTextures: the mesh pass writes the nearest draw at the picked pixel into a feedback buffer, with the material it was drawn with. */
namespace UE::Renderer::DebugViewModes::SampledTextures
{
	inline const FLazyName SampledTexturesEndpoint(TEXT("MetaPass.SampledTextures"));

	/** The feedback buffer of MetaPass.SampledTextures, see UE::DebugViewModes::SampledTextures. */
	inline const FLazyName SampledTexturesFeedbackEndpointOutput(TEXT("Feedback"));

	/**
	 * Adds the material to the MetaPass.SampledTextures response data of the view family's render, returning its index there, which the
	 * material's draws write into the feedback. INDEX_NONE when the render doesn't draw the endpoint. Thread safe, for mesh draw setup tasks.
	 */
	int32 RegisterMaterial(const FSceneViewFamily& ViewFamily, const FMaterialRenderProxy& MaterialRenderProxy, const FMaterial& Material);

	/** The materials DVSM_SampledTextures draws in a render, registered by the mesh draw setup tasks. */
	class FMaterialRegistry
	{
	public:
		/** Returns the material's index in the response data's Materials. Thread safe. */
		int32 Register(const FMaterialRenderProxy& MaterialRenderProxy, const FMaterial& Material);

		/** The response data, once the pass's draws are set up. */
		FSampledTexturesResponseData GetResponseData(FIntPoint PickPosition);

	private:
		UE::FMutex Mutex;
		TArray<FSampledTexturesMaterial> Materials;
		TMap<const FMaterial*, int32> MaterialIndices;
	};

	/** The registry of the view family's render, or null when the render doesn't draw DVSM_SampledTextures. */
	FMaterialRegistry* FindMaterialRegistry(const FSceneViewFamily& ViewFamily);

	TConstArrayView<Private::FEndpointMode> GetEndpointModes();

	/** Adds the feedback buffers, one per view, picking the pixel of the parameters. */
	void AddPassOutputs(FRDGBuilder& GraphBuilder, TConstArrayView<FViewInfo> Views, const FInstancedStruct& Parameters, Private::FDebugViewPassOutputs& Outputs);

	/** Adds the view's feedback buffer and response data to the response. */
	void AddResponseOutputs(Requests::FResponseBuilder& Response, const FViewInfo& View, const FSampledTexturesPick& Pick, FMaterialRegistry& MaterialRegistry);

	/** Draws the mode the view mode compositor requested, DebugView being its endpoint's primary output, into the output. */
	void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const Private::FEndpointMode& EndpointMode,
		const FScreenPassTexture& DebugView, const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding);
}
