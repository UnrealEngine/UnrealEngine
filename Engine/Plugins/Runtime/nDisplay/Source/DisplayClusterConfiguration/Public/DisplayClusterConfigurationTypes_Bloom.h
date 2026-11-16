// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"

#include "DisplayClusterConfigurationTypes_Media.h"

#include "DisplayClusterConfigurationTypes_Bloom.generated.h"

class UMediaSource;


/** How the bloom map is encoded to travel from the map node to the render nodes. */
UENUM(BlueprintType)
enum class EDisplayClusterConfigurationBloomMapEncoding : uint8
{
	/** 10-bit RGB with the PQ curve, which any 10-bit video path carries. Values above 10000 times the transport exposure's white clip. */
	PQ UMETA(DisplayName = "PQ (10-bit)"),

	/** 16-bit float RGBA, unclipped. Needs a path that carries float: Shared Memory Media, or Rivermax set to its 16-bit float pixel format. */
	Linear UMETA(DisplayName = "Linear (16-bit float)"),
};


/**
 * Bloom on the outer viewports that is the same in every viewport and on every cluster node, so a light's glow crosses
 * viewport edges without a seam.
 *
 * Each outer viewport of the bloom's ViewPoint blurs its own image for the narrow bloom stages and reads the wide stages
 * from a map of the light around that ViewPoint's eye, which every viewport shares. On a cluster, a map node renders the
 * map and sends it to the render nodes over media; it arrives one frame late. A node that receives no map, and the editor
 * preview, render the map themselves.
 *
 * Bloom sizes are measured against the ViewPoint's frame (its Source Camera's field of view, or 90 degrees without one)
 * rather than each viewport's. The inner frustum, outer viewports assigned another ViewPoint or rendered on a GPU other
 * than the first, and views using Convolution bloom keep the engine's bloom, as does a view until its first map arrives.
 */
USTRUCT(BlueprintType)
struct DISPLAYCLUSTERCONFIGURATION_API FDisplayClusterConfiguration_BloomSettings
{
	GENERATED_BODY()

public:
	/**
	 * Replace the engine's bloom on the outer viewports with one that crosses viewport and node edges without a seam.
	 * Those viewports lose the engine's lens flares and bloom dirt mask, which the engine draws only with its own bloom.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (DisplayName = "Enable Seamless Bloom"))
	bool bEnabled = false;

	/**
	 * ViewPoint whose outer viewports get this bloom; the map is rendered at its eye. Outer viewports assigned another
	 * ViewPoint keep the engine's bloom. Empty uses the root actor's default ViewPoint.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (DisplayName = "ViewPoint", EditCondition = "bEnabled"))
	FString ViewPoint;

	/**
	 * Face size of the map of light around the ViewPoint, rounded up to a power of two. Bloom stages wider than about two
	 * of its texels read from it; narrower stages blur each viewport's own image and need the viewport's overscan to reach
	 * past its edges.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (ClampMin = 16, ClampMax = 512, EditCondition = "bEnabled"))
	int32 MapSize = 128;

	/**
	 * Face size of the cube rendered for the map, rounded up to a power of two and at least Map Size. Above Map Size it
	 * supersamples: each map texel averages (Capture Size / Map Size)^2 capture texels, so a light smaller than a map
	 * texel keeps its glow steady.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (ClampMin = 16, ClampMax = 2048, EditCondition = "bEnabled"))
	int32 CaptureSize = 512;

	/**
	 * Turn the cube by a fraction of a capture texel each frame and use the average of the last Temporal Frames, so a
	 * light smaller than a capture texel keeps its glow steady at little cost. A moving light's glow trails it by about
	 * half that many frames.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (DisplayName = "Temporal Anti-Aliasing", EditCondition = "bEnabled"))
	bool bTemporalAntiAliasing = true;

	/** Frames Temporal Anti-Aliasing averages, each with its own turn of the cube. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (ClampMin = 2, ClampMax = 32, EditCondition = "bEnabled && bTemporalAntiAliasing"))
	int32 TemporalFrames = 16;

	/** How the map is encoded for media. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (EditCondition = "bEnabled"))
	EDisplayClusterConfigurationBloomMapEncoding Encoding = EDisplayClusterConfigurationBloomMapEncoding::PQ;

	/**
	 * Exposure (EV100) the map is sent at: scene values are divided by 1.2 x 2^EV100 before encoding and multiplied back
	 * on arrival. Set it near the stage's exposure; PQ then carries values up to 10000 times an exposed white of 1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (ClampMin = -20, ClampMax = 40, UIMin = -5, UIMax = 20, EditCondition = "bEnabled"))
	float TransportExposure = 0.f;

	/**
	 * Map nodes, with the media output each sends the map through. Use a headless cluster node with no viewports, for
	 * example a second node on a spare GPU of a render machine: a map node with outer viewports renders the map a second
	 * time for them, a frame ahead of the render nodes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (DisplayName = "Map Node Media Outputs", EditCondition = "bEnabled"))
	TArray<FDisplayClusterConfigurationMediaOutputGroup> MediaOutputGroups;

	/** Render nodes, with the media source each receives the map from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bloom", meta = (DisplayName = "Render Node Media Inputs", EditCondition = "bEnabled"))
	TArray<FDisplayClusterConfigurationMediaInputGroup> MediaInputGroups;

public:
	/** Returns the media outputs the node sends the map through, empty if the node is not a map node. */
	TArray<FDisplayClusterConfigurationMediaOutputGroup> GetMapMediaOutputGroups(const FString& InClusterNodeId) const;

	/** Returns the media source the node receives the map from, or nullptr if it receives none. */
	UMediaSource* GetMapMediaSource(const FString& InClusterNodeId) const;

	/** Returns the face size of the map: Map Size as a power of two. */
	int32 GetMapSize() const;

	/** Returns the face size of the capture: Capture Size as a power of two, and no smaller than the map. */
	int32 GetCaptureSize() const;

	/** Returns how many frames the map averages: Temporal Frames, or 1 without Temporal Anti-Aliasing. */
	int32 GetTemporalFrames() const;

	/** Returns the scale applied to scene values before encoding. */
	float GetTransportScale() const;
};
