// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraBakerFunctionLibrary.h"

#include "AssetCompilingManager.h"
#include "Engine/EngineTypes.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Color.h"
#include "Math/Float16Color.h"
#include "Math/Matrix.h"
#include "Math/NumericLimits.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/Paths.h"
#include "NiagaraBakerOutput.h"
#include "NiagaraBakerRenderer.h"
#include "NiagaraBakerRendererOutputStaticMesh.h"
#include "NiagaraBakerSettings.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraWorldManager.h"
#include "ScopedTransaction.h"
#include "TextureResource.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraBakerFunctionLibrary)

#define LOCTEXT_NAMESPACE "NiagaraBakerFunctionLibrary"

namespace UE::Niagara::BakerFunctionLibrary
{
	/** A capture clears to black and an additive effect leaves a wide near-black tail, which would otherwise read as full coverage. */
	constexpr int32 VisibleLuminanceThreshold = 8;

	constexpr float PreviewFOVDegrees = 50.0f;

	/** Fraction of the half-frame the bounding sphere is fitted to, leaving a margin for particles the bounds lag behind. */
	constexpr float FrameFillFraction = 0.85f;

	/** Floor on the framed radius, so a system that spawns nothing still produces a sensibly scaled empty frame instead of a camera inside the origin. */
	constexpr float MinimumFramedRadius = 25.0f;

	constexpr int32 MaxPreviewFrames = 32;
	constexpr int32 MaxFrameSize = 1024;
	constexpr float MaxPreviewTimeSeconds = 120.0f;

	/** Keeps the tiles apart so a dark frame's edges stay findable against its neighbours. */
	const FColor SheetSeparatorColor(64, 64, 64, 255);
	constexpr int32 SheetSeparatorPixels = 2;

	FRotator MakeViewRotation(ENiagaraSystemPreviewView View)
	{
		FVector ViewDirection = FVector(0.0f, 1.0f, 0.0f);
		FVector ScreenUp = FVector::UpVector;
		switch (View)
		{
			case ENiagaraSystemPreviewView::Side:
				break;

			case ENiagaraSystemPreviewView::ThreeQuarter:
				ViewDirection = FVector(0.6124f, 0.6124f, -0.5f);
				break;

			case ENiagaraSystemPreviewView::Top:
				ViewDirection = FVector(0.0f, 0.0f, -1.0f);
				ScreenUp = FVector::ForwardVector;
				break;

			case ENiagaraSystemPreviewView::Bottom:
				ViewDirection = FVector(0.0f, 0.0f, 1.0f);
				ScreenUp = FVector::ForwardVector;
				break;
		}

		// The capture takes its forward from the rotator's Z axis and its screen right and up from the
		// rotator's X and Y, so the rotation has to be built from that basis rather than from Euler angles.
		ViewDirection = ViewDirection.GetSafeNormal();
		const FVector CameraRight = (ScreenUp ^ ViewDirection).GetSafeNormal();
		const FVector CameraUp = (ViewDirection ^ CameraRight).GetSafeNormal();
		return FMatrix(CameraRight, CameraUp, ViewDirection, FVector::ZeroVector).Rotator();
	}

	void MeasureFrame(const TArray<FColor>& Pixels, FIntPoint FrameSize, FNiagaraPreviewFrame& OutFrame)
	{
		int64 LuminanceSum = 0;
		int32 VisiblePixels = 0;
		FIntRect LitBounds(MAX_int32, MAX_int32, MIN_int32, MIN_int32);

		for (int32 Y = 0; Y < FrameSize.Y; ++Y)
		{
			for (int32 X = 0; X < FrameSize.X; ++X)
			{
				const FColor& Pixel = Pixels[(Y * FrameSize.X) + X];
				const int32 Luminance = ((Pixel.R * 299) + (Pixel.G * 587) + (Pixel.B * 114)) / 1000;
				LuminanceSum += Luminance;
				if (Luminance > VisibleLuminanceThreshold)
				{
					++VisiblePixels;
					LitBounds.Min.X = FMath::Min(LitBounds.Min.X, X);
					LitBounds.Min.Y = FMath::Min(LitBounds.Min.Y, Y);
					LitBounds.Max.X = FMath::Max(LitBounds.Max.X, X + 1);
					LitBounds.Max.Y = FMath::Max(LitBounds.Max.Y, Y + 1);
				}
			}
		}

		const float TotalPixels = float(FrameSize.X * FrameSize.Y);
		OutFrame.Coverage = float(VisiblePixels) / TotalPixels;
		OutFrame.MeanLuminance = float(double(LuminanceSum) / double(TotalPixels)) / 255.0f;
		OutFrame.LitBounds = VisiblePixels > 0 ? LitBounds : FIntRect(0, 0, 0, 0);
	}

	/** Tiles roughly square, since a single row of more than a few frames is too wide to read at once. */
	FIntPoint MakeSheetGrid(int32 NumFrames)
	{
		const int32 Columns = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(float(NumFrames))));
		return FIntPoint(Columns, FMath::DivideAndRoundUp(NumFrames, Columns));
	}

	FString MakeFrameFileName(int32 FrameIndex, float TimeSeconds)
	{
		return FString::Printf(TEXT("Frame_%03d_%.2fs.png"), FrameIndex, TimeSeconds);
	}

	/** Keyed on the package rather than the asset name, which two systems in different folders can share. */
	FString MakeDefaultDirectory(const UNiagaraSystem& System)
	{
		FString PackagePath = System.GetPackage()->GetName();
		PackagePath.RemoveFromStart(TEXT("/"));
		return FPaths::ProjectSavedDir() / TEXT("NiagaraPreview") / PackagePath;
	}

	/** A shorter sequence than last time would otherwise leave the tail of the previous one looking current. */
	void DeletePreviousFrames(const FString& Directory)
	{
		TArray<FString> PreviousFrames;
		IFileManager::Get().FindFiles(PreviousFrames, *(Directory / TEXT("Frame_*.png")), true, false);
		for (const FString& PreviousFrame : PreviousFrames)
		{
			IFileManager::Get().Delete(*(Directory / PreviousFrame));
		}
	}

	bool WriteContactSheet(const TArray<TArray<FColor>>& FramePixels, FIntPoint FrameSize, FIntPoint Grid, const FString& FilePath)
	{
		const FIntPoint SheetSize(
			(Grid.X * FrameSize.X) + ((Grid.X - 1) * SheetSeparatorPixels),
			(Grid.Y * FrameSize.Y) + ((Grid.Y - 1) * SheetSeparatorPixels));

		TArray<FColor> SheetPixels;
		SheetPixels.Init(SheetSeparatorColor, SheetSize.X * SheetSize.Y);

		for (int32 FrameIndex = 0; FrameIndex < FramePixels.Num(); ++FrameIndex)
		{
			const FIntPoint Origin(
				(FrameIndex % Grid.X) * (FrameSize.X + SheetSeparatorPixels),
				(FrameIndex / Grid.X) * (FrameSize.Y + SheetSeparatorPixels));

			for (int32 Row = 0; Row < FrameSize.Y; ++Row)
			{
				FMemory::Memcpy(
					&SheetPixels[((Origin.Y + Row) * SheetSize.X) + Origin.X],
					&FramePixels[FrameIndex][Row * FrameSize.X],
					FrameSize.X * sizeof(FColor));
			}
		}

		return FImageUtils::SaveImageByExtension(*FilePath, FImageView(SheetPixels.GetData(), SheetSize.X, SheetSize.Y));
	}

	/**
	 * Renders the system at each of Times into OutFramePixels, filling the matching per-frame statistics and
	 * the framing bounds on OutSequence.
	 *
	 * Runs headless in its own preview scene with no editor window. Framing has to know how far the simulation
	 * travels, which costs a first pass over the times to gather bounds.
	 */
	bool RenderFrames(
		UNiagaraSystem& System,
		const TArray<float>& Times,
		FIntPoint FrameSize,
		ENiagaraSystemPreviewView View,
		TArray<TArray<FColor>>& OutFramePixels,
		FNiagaraPreviewSequence& OutSequence)
	{
		System.WaitForCompilationComplete(true, false);

		UNiagaraBakerSettings* PreviewSettings = NewObject<UNiagaraBakerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		PreviewSettings->bRenderComponentOnly = true;
		PreviewSettings->bLockToSimulationFrameRate = false;
		PreviewSettings->CurrentCameraIndex = int32(ENiagaraBakerViewMode::Perspective);

		FNiagaraBakerCameraSettings& Camera = PreviewSettings->GetCurrentCamera();
		Camera.ViewMode = ENiagaraBakerViewMode::Perspective;
		Camera.ViewportRotation = MakeViewRotation(View);
		Camera.FOV = PreviewFOVDegrees;
		Camera.bUseAspectRatio = true;
		Camera.AspectRatio = float(FrameSize.X) / float(FrameSize.Y);

		FNiagaraBakerRenderer BakerRenderer(&System);
		BakerRenderer.SetBakerSettingsOverride(PreviewSettings);

		UNiagaraComponent* PreviewComponent = BakerRenderer.GetPreviewComponent();
		if (PreviewComponent == nullptr)
		{
			OutSequence.Errors.Emplace(TEXT("Failed to create a preview scene for the system."));
			return false;
		}

		// Matches the bake path: an unfinished material or mesh compile renders as a placeholder and the frames silently lie.
		UMaterialInterface::SubmitRemainingJobsForWorld(BakerRenderer.GetWorld());
		FAssetCompilingManager::Get().FinishAllCompilation();

		FBoxSphereBounds SimulatedBounds(ForceInit);
		bool bHasBounds = false;
		for (float Time : Times)
		{
			BakerRenderer.SetAbsoluteTime(Time);
			const FBoxSphereBounds FrameBounds = PreviewComponent->Bounds;
			SimulatedBounds = bHasBounds ? SimulatedBounds + FrameBounds : FrameBounds;
			bHasBounds = true;
		}

		const float FramedRadius = FMath::Max(float(SimulatedBounds.SphereRadius), MinimumFramedRadius);
		if (SimulatedBounds.SphereRadius < MinimumFramedRadius)
		{
			OutSequence.Warnings.Emplace(FString::Printf(TEXT("Simulation bounds radius is only %f, framing at %f instead. The system may not be spawning anything."), SimulatedBounds.SphereRadius, FramedRadius));
		}

		// The projection derives its vertical FOV from the horizontal one, so a non-square frame has to be
		// fitted to whichever axis is narrower or the bounds overflow it.
		const float HalfHorizontalFOV = FMath::DegreesToRadians(PreviewFOVDegrees) * 0.5f;
		const float HalfVerticalFOV = FMath::Atan(FMath::Tan(HalfHorizontalFOV) / Camera.AspectRatio);
		const float HalfNarrowFOV = FMath::Min(HalfHorizontalFOV, HalfVerticalFOV);

		Camera.ViewportLocation = SimulatedBounds.Origin;
		Camera.OrbitDistance = FramedRadius / (FMath::Tan(HalfNarrowFOV) * FrameFillFraction);

		OutSequence.BoundsOrigin = SimulatedBounds.Origin;
		OutSequence.BoundsExtent = SimulatedBounds.BoxExtent;

		UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
		RenderTarget->AddToRoot();
		RenderTarget->ClearColor = FLinearColor::Black;
		RenderTarget->TargetGamma = 1.0f;
		RenderTarget->InitCustomFormat(FrameSize.X, FrameSize.Y, PF_FloatRGBA, false);

		bool bRendered = true;
		OutFramePixels.Reserve(Times.Num());
		OutSequence.Frames.Reserve(Times.Num());
		for (float Time : Times)
		{
			BakerRenderer.SetAbsoluteTime(Time);
			BakerRenderer.RenderSceneCapture(RenderTarget, ESceneCaptureSource::SCS_FinalColorLDR);

			TArray<FFloat16Color> CapturedPixels;
			RenderTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(CapturedPixels);

			TArray<FColor>& Pixels = OutFramePixels.AddDefaulted_GetRef();
			Pixels.Reserve(FrameSize.X * FrameSize.Y);
			for (const FFloat16Color& CapturedPixel : CapturedPixels)
			{
				// SCS_FinalColorLDR is already display encoded, so this quantises rather than converting gamma.
				FColor Pixel = FLinearColor(CapturedPixel).QuantizeRound();
				Pixel.A = 255;
				Pixels.Emplace(Pixel);
			}

			if (Pixels.Num() != FrameSize.X * FrameSize.Y)
			{
				OutSequence.Errors.Emplace(FString::Printf(TEXT("Capture at %f seconds read back %d pixels, expected %d."), Time, Pixels.Num(), FrameSize.X * FrameSize.Y));
				bRendered = false;
				break;
			}

			FNiagaraPreviewFrame& Frame = OutSequence.Frames.AddDefaulted_GetRef();
			Frame.TimeSeconds = Time;
			MeasureFrame(Pixels, FrameSize, Frame);
		}

		RenderTarget->RemoveFromRoot();

		if (UWorld* World = BakerRenderer.GetWorld())
		{
			if (FNiagaraWorldManager* WorldManager = FNiagaraWorldManager::Get(World))
			{
				WorldManager->FlushComputeAndDeferredQueues(true);
			}
		}

		return bRendered;
	}
}

void UNiagaraBakerFunctionLibrary::CaptureNiagaraToStaticMesh(UNiagaraComponent* ComponentToCapture, UStaticMesh* StaticMeshOutput, FNiagaraRendererReadbackParameters ReadbackParameters)
{
#if WITH_NIAGARA_RENDERER_READBACK
	NiagaraRendererReadback::EnqueueReadback(
		ComponentToCapture,
		[ComponentToCapture, StaticMeshOutput](const FNiagaraRendererReadbackResult& ReadbackResult)
		{
			// Failed or no data
			if (ReadbackResult.NumVertices == 0)
			{
				return;
			}

			FNiagaraBakerRendererOutputStaticMesh::ConvertReadbackResultsToStaticMesh(ReadbackResult, StaticMeshOutput);
		},
		ReadbackParameters
	);
#endif
}

bool UNiagaraBakerFunctionLibrary::BakeNiagaraSystem(UNiagaraSystem* NiagaraSystem, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
{
	OutErrors.Empty();
	OutWarnings.Empty();

	if (NiagaraSystem == nullptr)
	{
		OutErrors.Emplace(TEXT("No system provided to bake."));
		return false;
	}

	NiagaraSystem->WaitForCompilationComplete(true);

	FNiagaraBakerRenderer BakerRenderer(NiagaraSystem);
	FNiagaraBakerFeedbackContext FeedbackContext = BakerRenderer.RenderBaker();

	OutErrors = MoveTemp(FeedbackContext.Errors);
	OutWarnings = MoveTemp(FeedbackContext.Warnings);

	return OutErrors.Num() == 0;
}

UNiagaraBakerSettings* UNiagaraBakerFunctionLibrary::GetNiagaraBakerSettings(UNiagaraSystem* NiagaraSystem)
{
	return NiagaraSystem ? NiagaraSystem->GetBakerSettings() : nullptr;
}

UNiagaraBakerOutput* UNiagaraBakerFunctionLibrary::AddNiagaraBakerOutput(UNiagaraSystem* NiagaraSystem, TSubclassOf<UNiagaraBakerOutput> OutputClass)
{
	// An abstract class would give us a null output, which the bake loop has no reason to defend against
	if (NiagaraSystem == nullptr || OutputClass.Get() == nullptr || OutputClass->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	UNiagaraBakerSettings* BakerSettings = NiagaraSystem->GetBakerSettings();
	UNiagaraBakerOutput* NewOutput = NewObject<UNiagaraBakerOutput>(BakerSettings, OutputClass);

	const FScopedTransaction Transaction(LOCTEXT("AddOutput", "Add Output"));
	BakerSettings->Modify();
	BakerSettings->Outputs.Add(NewOutput);
	return NewOutput;
}

FNiagaraPreviewSequence UNiagaraBakerFunctionLibrary::PreviewNiagaraSystem(UNiagaraSystem* NiagaraSystem, float StartSeconds, float EndSeconds, int32 NumFrames, ENiagaraSystemPreviewView View, int32 FrameSize, const FString& OutputDirectory)
{
	using namespace UE::Niagara::BakerFunctionLibrary;

	FNiagaraPreviewSequence Result;
	if (NiagaraSystem == nullptr)
	{
		Result.Errors.Emplace(TEXT("No system provided to preview."));
		return Result;
	}

	if (NumFrames < 1 || NumFrames > MaxPreviewFrames)
	{
		Result.Errors.Emplace(FString::Printf(TEXT("Requested %d frames, which is outside the supported range of 1 to %d."), NumFrames, MaxPreviewFrames));
		return Result;
	}

	if (FrameSize < 1 || FrameSize > MaxFrameSize)
	{
		Result.Errors.Emplace(FString::Printf(TEXT("Frame size %d is outside the supported range of 1 to %d."), FrameSize, MaxFrameSize));
		return Result;
	}

	if (!FMath::IsFinite(StartSeconds) || !FMath::IsFinite(EndSeconds) || StartSeconds < 0.0f || EndSeconds < StartSeconds || EndSeconds > MaxPreviewTimeSeconds)
	{
		Result.Errors.Emplace(FString::Printf(TEXT("Times %f to %f are not an ascending window within 0 to %f seconds."), StartSeconds, EndSeconds, MaxPreviewTimeSeconds));
		return Result;
	}

	TArray<float> Times;
	Times.Reserve(NumFrames);
	for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
	{
		const float Alpha = NumFrames > 1 ? float(FrameIndex) / float(NumFrames - 1) : 0.0f;
		Times.Emplace(FMath::Lerp(StartSeconds, EndSeconds, Alpha));
	}

	const FIntPoint FrameDimensions(FrameSize, FrameSize);
	TArray<TArray<FColor>> FramePixels;
	if (!RenderFrames(*NiagaraSystem, Times, FrameDimensions, View, FramePixels, Result))
	{
		return Result;
	}

	const bool bOwnedDirectory = OutputDirectory.IsEmpty();
	const FString Directory = FPaths::ConvertRelativePathToFull(bOwnedDirectory ? MakeDefaultDirectory(*NiagaraSystem) : OutputDirectory);
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		Result.Errors.Emplace(FString::Printf(TEXT("Failed to create the output directory '%s'."), *Directory));
		return Result;
	}

	// Only our own directory is safe to tidy; a caller's may hold Frame_*.png this never wrote.
	if (bOwnedDirectory)
	{
		DeletePreviousFrames(Directory);
	}

	for (int32 FrameIndex = 0; FrameIndex < Result.Frames.Num(); ++FrameIndex)
	{
		FNiagaraPreviewFrame& Frame = Result.Frames[FrameIndex];
		Frame.ImagePath = Directory / MakeFrameFileName(FrameIndex, Frame.TimeSeconds);

		const FImageView FrameView(FramePixels[FrameIndex].GetData(), FrameDimensions.X, FrameDimensions.Y);
		if (!FImageUtils::SaveImageByExtension(*Frame.ImagePath, FrameView))
		{
			Result.Errors.Emplace(FString::Printf(TEXT("Failed to write the frame captured at %f seconds to '%s'."), Frame.TimeSeconds, *Frame.ImagePath));
			return Result;
		}
	}

	Result.SheetGrid = MakeSheetGrid(Result.Frames.Num());
	Result.SheetImagePath = Directory / TEXT("Sequence.png");
	if (!WriteContactSheet(FramePixels, FrameDimensions, Result.SheetGrid, Result.SheetImagePath))
	{
		Result.Errors.Emplace(FString::Printf(TEXT("Failed to write the contact sheet to '%s'."), *Result.SheetImagePath));
		return Result;
	}

	Result.bSucceeded = true;
	return Result;
}

#undef LOCTEXT_NAMESPACE
