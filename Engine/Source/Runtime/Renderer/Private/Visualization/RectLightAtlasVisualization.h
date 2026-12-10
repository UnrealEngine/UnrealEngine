// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "RectLightAtlasVisualization.generated.h"

class FRDGBuilder;
class FSceneRenderer;

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

/** FRequest::Parameters of RectLightAtlas.Atlas. */
USTRUCT()
struct FRectLightAtlasRequestParameters
{
	GENERATED_BODY()

	/** The mip of the atlas to return, clamped to the atlas's mips. */
	UPROPERTY()
	int32 MipIndex = 0;
};

/** A region of the rect light atlas, in mip 0 texels. */
USTRUCT()
struct FRectLightAtlasRegion
{
	GENERATED_BODY()

	UPROPERTY()
	FIntPoint Min = FIntPoint::ZeroValue;

	UPROPERTY()
	FIntPoint Max = FIntPoint::ZeroValue;
};

/** A slot of the rect light atlas. */
USTRUCT()
struct FRectLightAtlasSlot
{
	GENERATED_BODY()

	UPROPERTY()
	FRectLightAtlasRegion Region;

	/** The last mip the slot is filtered into. Its texels in the mips above are undefined. */
	UPROPERTY()
	int32 MaxMipIndex = 0;
};

/** FResponse::Data of RectLightAtlas.Atlas. */
USTRUCT()
struct FRectLightAtlasResponseData
{
	GENERATED_BODY()

	/** The resolution of mip 0 and the number of mips, or zero when no rect light uses a source texture. */
	UPROPERTY()
	FIntPoint Resolution = FIntPoint::ZeroValue;

	UPROPERTY()
	int32 MipCount = 0;

	/** The mip in the Atlas output. */
	UPROPERTY()
	int32 MipIndex = 0;

	/** The pixel format of the atlas, e.g. PF_FloatR11G11B10. */
	UPROPERTY()
	FString Format;

	/** The mip bias applied to the source textures to fit them in the atlas. */
	UPROPERTY()
	int32 SourceTextureMipBias = 0;

	/** The slots holding a source texture. */
	UPROPERTY()
	TArray<FRectLightAtlasSlot> Slots;

	/** The packer's skyline: new slots are allocated on top of these. */
	UPROPERTY()
	TArray<FRectLightAtlasRegion> Horizons;

	/** The holes left by removed slots, which new slots are allocated from first. */
	UPROPERTY()
	TArray<FRectLightAtlasRegion> FreeRects;

	/** The settings of r.RectLightAtlas.ForceUpdate, ResetOnChange and ClearAtlas. */
	UPROPERTY()
	bool bForceUpdate = false;

	UPROPERTY()
	bool bResetOnChange = false;

	UPROPERTY()
	bool bClearAtlas = false;
};

namespace UE::Renderer::RectLightAtlas
{
	inline const FLazyName AtlasEndpoint(TEXT("RectLightAtlas.Atlas"));

	/** The output of RectLightAtlas.Atlas. */
	inline const FLazyName AtlasEndpointOutput(TEXT("Atlas"));

	/** Answers the endpoints after all rendering. Called by FVisualizationEndpointsExtension. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer);
}

/**
 * The rect light atlas view mode of FRenderTargetViewModeCompositor: translates r.RectLightAtlas.Debug to requests for
 * RectLightAtlas.Atlas, and draws the atlas with its slots, horizons and free rects outlined, and its statistics.
 */
namespace UE::Renderer::RectLightAtlas::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
