// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "NiagaraRendererReadback.h"

#include "NiagaraBakerFunctionLibrary.generated.h"

class UNiagaraBakerOutput;
class UNiagaraBakerSettings;
class UNiagaraComponent;
class UNiagaraSystem;
class UStaticMesh;

/**
 * Where the preview camera sits relative to the simulation it is framing.
 * These exist so callers never have to reason about the baker's orbit rotator, whose orbit axis is
 * the rotator's Z, making Roll read as elevation and Pitch as screen roll.
 */
UENUM(BlueprintType)
enum class ENiagaraSystemPreviewView : uint8
{
	/** Level with the bounds centre, world up on screen up. */
	Side,
	/** Raised thirty degrees and swung forty five degrees off Side. */
	ThreeQuarter,
	/** Looking straight down, world +X on screen up. */
	Top,
	/** Looking straight up, world +X on screen up. */
	Bottom,
};

/** One rendered frame of a preview sequence, and the statistics needed to judge it without opening the image. */
USTRUCT(BlueprintType)
struct FNiagaraPreviewFrame
{
	GENERATED_BODY()

	/** Simulation age this frame was captured at, in seconds from spawn. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	float TimeSeconds = 0.0f;

	/** Absolute path of the PNG written for this frame. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	FString ImagePath;

	/**
	 * Fraction of the frame brighter than the background, 0-1.
	 * Near zero means nothing was visible, which covers spawning nothing at this age, emitting black, and
	 * having no enabled renderer. It does not tell those apart.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	float Coverage = 0.0f;

	/** Mean brightness over the whole frame, 0-1. Rises with both a larger and a brighter effect. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	float MeanLuminance = 0.0f;

	/**
	 * Pixel bounding box of everything counted by Coverage, Min inclusive and Max exclusive.
	 * A box against the frame edge means the effect is clipped; an empty box means nothing was visible.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	FIntRect LitBounds;
};

/** Frames from one preview, plus what the camera was framed to. */
USTRUCT(BlueprintType)
struct FNiagaraPreviewSequence
{
	GENERATED_BODY()

	/** True when every requested frame was captured and written to disk. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	bool bSucceeded = false;

	/**
	 * Absolute path of the contact sheet, which is every frame tiled into one image in time order, left to
	 * right then top to bottom. Look at this first; the individual frames are only worth opening to see detail.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	FString SheetImagePath;

	/** Columns and rows the contact sheet was tiled into, so a tile can be mapped back to a frame index. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	FIntPoint SheetGrid = FIntPoint::ZeroValue;

	/** One entry per captured frame, in time order. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	TArray<FNiagaraPreviewFrame> Frames;

	/** Centre of the simulation bounds the camera was framed to, in world centimetres. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	FVector BoundsOrigin = FVector::ZeroVector;

	/** Half-extents of those bounds, which is the quickest way to check an effect's scale. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	FVector BoundsExtent = FVector::ZeroVector;

	/** Non-fatal adjustments, such as framing a system whose bounds came back degenerate. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	TArray<FString> Warnings;

	/** Why the preview failed; empty on success. */
	UPROPERTY(BlueprintReadOnly, Category = "Niagara Baker")
	TArray<FString> Errors;
};

UCLASS(MinimalAPI)
class UNiagaraBakerFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker", WorldContext = "WorldContextObject", UnsafeDuringActorConstruction = "true"))
	static void CaptureNiagaraToStaticMesh(UNiagaraComponent* ComponentToCapture, UStaticMesh* StaticMeshOutput, FNiagaraRendererReadbackParameters ReadbackParameters = FNiagaraRendererReadbackParameters());

	/**
	Runs the baker over the system, generating every output in its baker settings.
	Returns false if anything failed, with the reason in OutErrors.
	*/
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Bake"))
	static bool BakeNiagaraSystem(UNiagaraSystem* NiagaraSystem, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);

	/** Baker settings for the system, creating the default set if it has none.  Configure these before calling BakeNiagaraSystem. */
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Settings"))
	static UNiagaraBakerSettings* GetNiagaraBakerSettings(UNiagaraSystem* NiagaraSystem);

	/** Appends an output of the given class, i.e. NiagaraBakerOutputTexture2D, and returns it so the caller can configure it. */
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Output", DeterminesOutputType = "OutputClass"))
	static UNiagaraBakerOutput* AddNiagaraBakerOutput(UNiagaraSystem* NiagaraSystem, TSubclassOf<UNiagaraBakerOutput> OutputClass);

	/**
	Renders a system over a window of simulation time and writes the frames to disk as PNGs, along with a
	contact sheet of all of them tiled into one image.

	Needs no baker outputs configured and modifies neither the system nor its baker settings.

	The camera is framed from the bounds the simulation reaches across the window, so framing changes with the
	window requested. Frames are tone mapped LDR over black, so an additive effect that reads as a faint haze
	in the viewport can saturate to white here; judge shape and motion from these, not exposure.

	Emitters without Determinism set re-seed on every call, so two runs of the same system differ and the
	framing pass can disagree with the particles that end up rendered. Do not diff frames across runs.

	@param StartSeconds		Simulation age of the first frame, in seconds from spawn.
	@param NumFrames		Spaced evenly across the window, including both ends. At most 32.
	@param FrameSize		Square, in pixels. At most 1024.
	@param OutputDirectory	Defaults to Saved/NiagaraPreview/<SystemName>, which previous frames are cleared
							from. A directory you supply is only written to.
	*/
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Preview Sequence Render"))
	static FNiagaraPreviewSequence PreviewNiagaraSystem(UNiagaraSystem* NiagaraSystem, float StartSeconds = 0.0f, float EndSeconds = 4.0f, int32 NumFrames = 8, ENiagaraSystemPreviewView View = ENiagaraSystemPreviewView::ThreeQuarter, int32 FrameSize = 256, const FString& OutputDirectory = TEXT(""));
};
