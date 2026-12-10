// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Math/Vector2D.h"
#include "PixelFormat.h"
#include "RenderRequest.h"
#include "StructUtils/InstancedStruct.h"
#include "Subsystems/EngineSubsystem.h"
#include "Tickable.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "RenderResourceCaptureSubsystem.generated.h"

class UTextureRenderTarget2D;
class UWorld;
struct FRenderResourceCaptureTexture;

namespace UE::RenderResourceCapture::Private
{
	class FCaptureExtension;
	struct FCapture;
	struct FEndpointListing;
	struct FTestAccess;

	/** Write owned readback bytes as raw data or an image selected by FilePath's extension. */
	bool WriteCaptureFile(TArray<uint8> Bytes, const FRenderResourceCaptureTexture& Texture, const FString& FilePath, bool bInvertAlpha = false, bool bFinalColor = false);
}

/** How a texture output is cropped and scaled before it is read back. Buffer outputs require the defaults. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureTextureRequest
{
	GENERATED_BODY()

	/** Minimum normalized crop corner, applied before scaling. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector2D CropMin = FVector2D::ZeroVector;

	/** Maximum normalized crop corner, applied before scaling. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector2D CropMax = FVector2D::UnitVector;

	/** Point-sampled scale in (0, 1]: below 1 downsamples. */
	UPROPERTY(meta = (PythonReadWrite))
	float Scale = 1.0f;
};

/** One endpoint output to capture, and where its bytes go. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureOutputRequest
{
	GENERATED_BODY()

	/** Name of the output, a texture or a buffer; empty selects the endpoint's only output and must be the only one requested. */
	UPROPERTY(meta = (PythonReadWrite))
	FName Name;

	/** Crop and scale, for a texture output. */
	UPROPERTY(meta = (PythonReadWrite))
	FRenderResourceCaptureTextureRequest Texture;

	/**
	 * Optional path under Saved/RenderResourceCaptures: .bin for raw data, .png/.exr for textures. Empty returns bytes in Data.
	 * PNG clamps HDR values; EXR preserves them. FinalColor/Color uses sRGB PNG and linearized packed 10-bit EXR.
	 * Existing files are overwritten; use unique paths for concurrent captures.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	FString FilePath;

	/** Invert alpha for PNG/EXR export, converting scene-color throughput to opacity. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bInvertAlpha = false;
};

/** Capture settings for one endpoint, copied when the capture starts. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureRequest
{
	GENERATED_BODY()

	/** Renderer endpoint to request. */
	UPROPERTY(meta = (PythonReadWrite))
	FName Endpoint = TEXT("FinalColor");

	/** Most private endpoint access accepted. Private opts into renderer implementation resources for debugging. */
	UPROPERTY(meta = (PythonReadWrite))
	ERenderEndpointAccess AcceptedAccess = ERenderEndpointAccess::Public;

	/** Render context used to select the rendering pass. */
	UPROPERTY(meta = (PythonReadWrite))
	FName Context;

	/** Zero-based index of the view within its view family. */
	UPROPERTY(meta = (PythonReadWrite))
	int32 ViewIndex = 0;

	/** Endpoint request parameters; an empty value selects endpoint defaults. */
	UPROPERTY(meta = (PythonReadWrite))
	FInstancedStruct Parameters;

	/** Outputs to capture from the same render, each once. Empty captures the endpoint's only output, uncropped, in Data. */
	UPROPERTY(meta = (PythonReadWrite))
	TArray<FRenderResourceCaptureOutputRequest> Outputs;
};

/** Whether a captured output is a texture or a buffer. */
UENUM(meta = (PythonType))
enum class ERenderResourceCaptureOutputKind : uint8
{
	Texture,
	Buffer,
};

/** Layout of captured texture pixels, with the crop and scale applied to them. Endpoint descriptions explain the pixel values. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureTexture
{
	GENERATED_BODY()

	/** Width and height of the captured texture in pixels. */
	UPROPERTY(meta = (PythonReadOnly))
	FIntPoint Size = FIntPoint::ZeroValue;

	/** Unreal pixel-format name describing each pixel's storage layout. */
	UPROPERTY(meta = (PythonReadOnly))
	FString PixelFormat;

	/** The pixel format PixelFormat names, for conversions such as ConvertRAWSurfaceDataToFColor. */
	UPROPERTY(meta = (PythonReadOnly))
	TEnumAsByte<EPixelFormat> Format = PF_Unknown;

	/** Distance in bytes between consecutive rows in Data. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 RowStrideBytes = 0;

	/** Minimum normalized crop corner applied to the source output. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector2D CropMin = FVector2D::ZeroVector;

	/** Maximum normalized crop corner applied to the source output. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector2D CropMax = FVector2D::UnitVector;

	/** Point-sampled scale applied to the source output. */
	UPROPERTY(meta = (PythonReadOnly))
	float Scale = 1.0f;
};

/** One captured output in CPU memory or a file: texture pixels or buffer bytes. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureOutput
{
	GENERATED_BODY()

	/** Name of the captured output. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	/** Whether the output is a texture or a buffer. */
	UPROPERTY(meta = (PythonReadOnly))
	ERenderResourceCaptureOutputKind Kind = ERenderResourceCaptureOutputKind::Texture;

	/** Pixel layout and applied crop and scale, for a texture output; defaults for a buffer. */
	UPROPERTY(meta = (PythonReadOnly))
	FRenderResourceCaptureTexture Texture;

	/**
	 * A texture's packed pixel rows in Texture.PixelFormat, with little-endian multibyte values, or a buffer's bytes in the layout
	 * its endpoint description defines. Empty when written to FilePath. Python: bytes(output.data.copy()).
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<uint8> Data;

	/** Full path of the raw .bin file or encoded .png/.exr image, when the request named one; Texture describes the source pixels. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FilePath;
};

/** Outputs and metadata of a successful capture. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureResponse
{
	GENERATED_BODY()

	/** Frame counter of the view family that supplied the captured outputs. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 FrameNumber = -1;

	/** Request parameters associated with the producer's response. */
	UPROPERTY(meta = (PythonReadOnly))
	FInstancedStruct ActualParameters;

	/** Additional CPU-side data supplied by the producer; its endpoint description defines the type. */
	UPROPERTY(meta = (PythonReadOnly))
	FInstancedStruct ProducerData;

	/** Captured outputs, in request order: one per requested output, or the endpoint's only output when none was named. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FRenderResourceCaptureOutput> Outputs;
};

/** Discovery information about a renderer endpoint. */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FRenderResourceCaptureEndpointInfo
{
	GENERATED_BODY()

	/** Advertised endpoint name. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	/** Access required to capture this endpoint. */
	UPROPERTY(meta = (PythonReadOnly))
	ERenderEndpointAccess Access = ERenderEndpointAccess::Public;

	/** Render context in which the endpoint was offered. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Context;

	/** Name of the endpoint's default texture output. */
	UPROPERTY(meta = (PythonReadOnly))
	FName PrimaryOutput;

	/** Reflected schema for the endpoint's request parameters. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UScriptStruct> ParametersType = nullptr;

	/** Producer-provided explanation of the endpoint and its outputs. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;
};

/**
 * Result of a capture. On failure, Error is "[Code] Reason", where Code names a renderer result code such as
 * BadRequest, NotFound or Unavailable; awaiting the result from Python raises it.
 */
UCLASS(MinimalAPI, meta = (PythonType))
class URenderResourceCaptureAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()
public:
	/** Response of a successful capture. */
	UPROPERTY(meta = (PythonReadOnly))
	FRenderResourceCaptureResponse Value;

	bool SetValue(FRenderResourceCaptureResponse InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/** Result of an endpoint listing. On failure, Error is "[Code] Reason"; awaiting the result from Python raises it. */
UCLASS(MinimalAPI, meta = (PythonType))
class URenderResourceCaptureEndpointsAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()
public:
	/** Endpoints the renders of the listed frame offered. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FRenderResourceCaptureEndpointInfo> Value;

	bool SetValue(TArray<FRenderResourceCaptureEndpointInfo> InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/**
 * Use this subsystem to inspect named renderer textures and buffers from Game/PIE or the active level editor viewport;
 * use USceneCaptureToolset for viewport screenshots, offscreen camera visualizations, and viewport recordings.
 */
UCLASS(MinimalAPI, meta = (PythonType))
class URenderResourceCaptureSubsystem : public UEngineSubsystem, public FTickableGameObject, public IToolsetProvider
{
	GENERATED_BODY()
public:
	URenderResourceCaptureSubsystem();

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}

	virtual UObject* ResolveToolDispatchTarget() const override;

	// Engine-wide ticking also services captures in the editor and while gameplay is paused.
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual bool IsTickableInEditor() const override
	{
		return true;
	}

	virtual bool IsTickableWhenPaused() const override
	{
		return true;
	}

	virtual TStatId GetStatId() const override;

	/** Whether this build supports discovery of the endpoints renders offer. */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API bool IsEndpointDiscoverySupported() const;

	/** Full path of the directory that captures with a FilePath are written under: the project's Saved/RenderResourceCaptures. */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API FString GetFileDirectory() const;

	/**
	 * Get the process-wide budget for retained GPU outputs in estimated bytes. Defaults to 256 MiB.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API int64 GetCaptureLimits() const;

	/**
	 * Set the process-wide budget for retained GPU outputs in estimated bytes and return the effective limit.
	 * Zero blocks new outputs. Negative values are rejected.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API int64 SetCaptureLimits(int64 MaxRetainedOutputBytes);

	/**
	 * List the endpoints offered by the renders of the next frame, across worlds and view families, without triggering a render.
	 * Completes once that frame ends; with no endpoint discovery in this build, or no rendering, completes right away with none.
	 * AcceptedAccess includes endpoints up to that level; Private includes renderer implementation resources for debugging.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API URenderResourceCaptureEndpointsAsyncResult* ListEndpoints(ERenderEndpointAccess AcceptedAccess = ERenderEndpointAccess::Public);

	/**
	 * Capture renderer resources asynchronously from World's next Game/PIE render or its active level editor viewport, without triggering a render.
	 * Files are saved on the capturing process's machine.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API URenderResourceCaptureAsyncResult* Capture(UWorld* World, const FRenderResourceCaptureRequest& Request);

	/**
	 * Capture renderer resources from World's Game/PIE or active level editor viewport to files, returning paths and metadata without pixel or buffer bytes.
	 * Request.Outputs must contain at least one output, with a relative .bin, .png, or .exr FilePath for every output.
	 * Files are saved under Saved/RenderResourceCaptures on the capturing process's machine.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, AIAccessMode = "Write"), Category = "Render Resource Capture")
	SCENECAPTURETOOLSET_API URenderResourceCaptureAsyncResult* CaptureToFiles(UWorld* World, const FRenderResourceCaptureRequest& Request);

private:
	friend struct UE::RenderResourceCapture::Private::FTestAccess;

	/**
	 * Validate the request and start a capture of the next render of World: into Target, or World's game viewport when Target
	 * is null. Returns a result that has already failed when the capture cannot start. Target is test only: editor automation
	 * has no game viewport, so tests capture renders they schedule into a target, through FTestAccess.
	 */
	URenderResourceCaptureAsyncResult* StartCapture(UWorld* World, UTextureRenderTarget2D* Target, const FRenderResourceCaptureRequest& Request);

	/** Captures in flight, including abandoned ones whose readback is still draining. */
	TArray<TSharedPtr<UE::RenderResourceCapture::Private::FCapture>> Captures;

	/** Endpoint listings waiting for their frame to end. */
	TArray<TSharedPtr<UE::RenderResourceCapture::Private::FEndpointListing>> EndpointListings;

	/** View extension that attaches pending captures to matching renders, created with the first capture. */
	TSharedPtr<UE::RenderResourceCapture::Private::FCaptureExtension, ESPMode::ThreadSafe> Extension;

	/** Whether subsystem shutdown has begun. */
	bool bShuttingDown = false;
};
