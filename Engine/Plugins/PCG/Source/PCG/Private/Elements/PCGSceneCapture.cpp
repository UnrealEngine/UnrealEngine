// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGSceneCapture.h"

#include "Data/PCGRenderTargetData.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"

#include "EngineUtils.h"
#include "Algo/AnyOf.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSceneCapture)

#define LOCTEXT_NAMESPACE "PCGSceneCaptureElement"

namespace PCGSceneCaptureConstants
{
	const FName BoundingShapeLabel = TEXT("BoundingShape");
}

TArray<FPCGPinProperties> UPCGSceneCaptureSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& BoundsPin = Properties.Emplace_GetRef(
		PCGSceneCaptureConstants::BoundingShapeLabel,
		EPCGDataType::Spatial,
		/*bInAllowMultipleConnections=*/true,
		/*bAllowMultipleData=*/false,
		LOCTEXT("BoundingShapePinTooltip", "Optional bounds to use instead of the PCG generation bounds. Note, bound overrides will always be axis aligned and top down."));
	BoundsPin.SetAdvancedPin();

	return Properties;
}

TArray<FPCGPinProperties> UPCGSceneCaptureSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::RenderTarget, /*bInAllowMultipleConnections=*/true, /*bAllowMultipleData=*/false);

	return Properties;
}

FPCGElementPtr UPCGSceneCaptureSettings::CreateElement() const
{
	return MakeShared<FPCGSceneCaptureElement>();
}

void FPCGSceneCaptureContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(SceneCaptureComponent);
	Collector.AddReferencedObject(RenderTarget);
}

bool FPCGSceneCaptureElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSceneCaptureElement::Execute);
	check(InContext);

	FPCGSceneCaptureContext* Context = static_cast<FPCGSceneCaptureContext*>(InContext);

	const UPCGSceneCaptureSettings* Settings = InContext->GetInputSettings<UPCGSceneCaptureSettings>();
	check(Settings);

	if (!Context->bSubmittedSceneCapture)
	{
		check(InContext->ExecutionSource.Get());

		const IPCGGraphExecutionState& ExecutionState = InContext->ExecutionSource->GetExecutionState();
		UWorld* World = ExecutionState.GetWorld();

		if (!World)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("InvalidWorld", "Invalid world. Cannot create USceneCaptureComponent."), InContext);
			return true;
		}

		if (Settings->TexelSize <= UE_DOUBLE_SMALL_NUMBER)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InvalidTexelSize", "Invalid texel size {0}. Must be greater than zero."), Settings->TexelSize), InContext);
			return true;
		}

		FTransform CaptureTransform = FTransform::Identity;
		FBox CaptureBounds(-FVector(1.0), FVector(1.0));
		bool bUnionWasCreated = false;

		if (const UPCGSpatialData* BoundingShape = Context->InputData.GetSpatialUnionOfInputsByPin(Context, PCGSceneCaptureConstants::BoundingShapeLabel, bUnionWasCreated))
		{
			// Spatial data does not have a transform, so scene captures through an overridden bounds must be top down and axis aligned.
			CaptureBounds = BoundingShape->GetBounds();
		}
		else
		{
			const FBox OriginalActorLocalBounds = ExecutionState.GetOriginalLocalSpaceBounds();
			CaptureTransform = ExecutionState.GetTransform();
			CaptureTransform.SetScale3D(CaptureTransform.GetScale3D() * 0.5 * (OriginalActorLocalBounds.Max - OriginalActorLocalBounds.Min));
			CaptureBounds = CaptureBounds.TransformBy(CaptureTransform);
		}

		if (!CaptureBounds.IsValid || CaptureBounds.GetVolume() <= UE_DOUBLE_SMALL_NUMBER)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("InvalidCaptureBounds", "Invalid capture bounds. Volume must be greater than zero."), InContext);
			return true;
		}

		const FVector CaptureBoundsLocation = CaptureBounds.GetCenter();
		const FQuat CaptureBoundsRotation = CaptureTransform.GetRotation().GetNormalized(); // Zero quat will return identity when normalized.
		const FVector CaptureBoundsSize = CaptureBounds.GetSize();
		const FVector SceneCaptureLocation = CaptureBoundsLocation + CaptureBoundsRotation.GetUpVector() * (CaptureBoundsSize.Z / 2.0);
		const FQuat SceneCaptureRotation = FQuat(CaptureBoundsRotation.GetUpVector(), FMath::DegreesToRadians(-90.0f)) * FQuat(CaptureBoundsRotation.GetRightVector(), FMath::DegreesToRadians(90.0f)) * CaptureBoundsRotation;
		const float OrthoWidth = FMath::Max(CaptureBoundsSize.X, CaptureBoundsSize.Y);

		Context->RenderTargetTransform = FTransform(
			CaptureBoundsRotation,
			CaptureBoundsLocation,
			FVector(OrthoWidth / 2.0f));

		const int32 MaxTextureDimension = GetMax2DTextureDimension();
		const int32 RenderTargetDimensions = FMath::RoundToInt(OrthoWidth / Settings->TexelSize);

		if (RenderTargetDimensions <= 0 || RenderTargetDimensions > MaxTextureDimension)
		{
			PCGLog::LogErrorOnGraph(
				FText::Format(LOCTEXT("InvalidDimensions", "Invalid render target dimensions ({0}, {1}), must be between (1, 1) and ({2}, {2})."),
					RenderTargetDimensions,
					RenderTargetDimensions,
					MaxTextureDimension),
				InContext);

			return true;
		}

		// Initialize render target.
		Context->RenderTarget = NewObject<UTextureRenderTarget2D>();
		Context->RenderTarget->SizeX = RenderTargetDimensions;
		Context->RenderTarget->SizeY = RenderTargetDimensions;
		Context->RenderTarget->RenderTargetFormat = Settings->PixelFormat;
		Context->RenderTarget->ClearColor = FLinearColor::Black;
		Context->RenderTarget->UpdateResource();

		// Setup scene capture.
		// @todo_pcg: To improve perf we could avoid relying on a USceneCaptureComponent2D, and do the scene capture ourselves.
		Context->SceneCaptureComponent = NewObject<USceneCaptureComponent2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Context->SceneCaptureComponent->bTickInEditor = false;
		Context->SceneCaptureComponent->SetComponentTickEnabled(false);
		Context->SceneCaptureComponent->SetVisibility(true);
		Context->SceneCaptureComponent->bCaptureEveryFrame = false;
		Context->SceneCaptureComponent->bCaptureOnMovement = false;
		Context->SceneCaptureComponent->TextureTarget = Context->RenderTarget;
		Context->SceneCaptureComponent->CaptureSource = Settings->CaptureSource;
		Context->SceneCaptureComponent->RegisterComponentWithWorld(World);
		Context->SceneCaptureComponent->ProjectionType = ECameraProjectionMode::Orthographic;
		Context->SceneCaptureComponent->OrthoWidth = OrthoWidth;
		Context->SceneCaptureComponent->SetWorldLocation(SceneCaptureLocation);
		Context->SceneCaptureComponent->SetWorldRotation(SceneCaptureRotation);

		// Gather actors and primitives for inclusion/exclusion filtering.
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FilterPrimitivesForCapture);

			Context->SceneCaptureComponent->PrimitiveRenderMode = Settings->bOnlyCaptureContentMatchingIncludedTags ? ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList : ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;

			for (TActorIterator<AActor> It(ExecutionState.GetWorld()); It; ++It)
			{
				AActor* Actor = *It;

				if (IsValid(Actor))
				{
					// Hide any actors marked for cleanup or exclusion.
					if (Actor->ActorHasTag(PCGHelpers::MarkedForCleanupPCGTag)
						|| (Settings->bExcludePCGContent && Actor->ActorHasTag(PCGHelpers::DefaultPCGActorTag))
						|| Algo::AnyOf(Settings->ExcludedTags, [Actor](const FName& InTag) { return Actor->ActorHasTag(InTag); }))
					{
						Context->SceneCaptureComponent->HiddenActors.Add(Actor);
					}
					// Show any actors marked for inclusion.
					else if (Settings->bOnlyCaptureContentMatchingIncludedTags && Algo::AnyOf(Settings->IncludedTags, [Actor](const FName& InTag) { return Actor->ActorHasTag(InTag); }))
					{
						Context->SceneCaptureComponent->ShowOnlyActors.Add(Actor);
					}

					TInlineComponentArray<UPrimitiveComponent*> Components(Actor);

					for (UPrimitiveComponent* Component : Components)
					{
						if (IsValid(Component))
						{
							// Hide any components marked for cleanup or exclusion.
							if (Component->ComponentHasTag(PCGHelpers::MarkedForCleanupPCGTag)
								|| (Settings->bExcludePCGContent && Component->ComponentHasTag(PCGHelpers::DefaultPCGTag))
								|| Algo::AnyOf(Settings->ExcludedTags, [Component](const FName& InTag) { return Component->ComponentHasTag(InTag); }))
							{
								Context->SceneCaptureComponent->HiddenComponents.Add(Component);
							}
							// Show any components marked for inclusion.
							else if (Settings->bOnlyCaptureContentMatchingIncludedTags && Algo::AnyOf(Settings->IncludedTags, [Component](const FName& InTag) { return Component->ComponentHasTag(InTag); }))
							{
								Context->SceneCaptureComponent->ShowOnlyComponents.Add(Component);
							}
						}
					}
				}
			}
		}

		// Perform scene capture.
		Context->SceneCaptureComponent->CaptureSceneDeferred();
		Context->bSubmittedSceneCapture = true;
		Context->bIsPaused = true;

		// Scene capture will be processed alongside the next render frame, so pause for one tick.
		FPCGModule::GetPCGModuleChecked().ExecuteNextTick([ContextHandle = Context->GetOrCreateHandle()]()
		{
			if (TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin())
			{
				if (FPCGContext* Context = SharedHandle->GetContext())
				{
					Context->bIsPaused = false;
				}
			}
		});

		return false;
	}

	// Cleanup scene capture.
	Context->SceneCaptureComponent->TextureTarget = nullptr;
	Context->SceneCaptureComponent->UnregisterComponent();

	// Initialize render target data.
	UPCGRenderTargetData* RenderTargetData = FPCGContext::NewObject_AnyThread<UPCGRenderTargetData>(InContext);
	RenderTargetData->Filter = Settings->Filter;
	RenderTargetData->Initialize(Context->RenderTarget, Context->RenderTargetTransform, Settings->bSkipReadbackToCPU, /*bInTakeOwnershipOfRenderTarget=*/true);

	FPCGTaggedData& OutputData = InContext->OutputData.TaggedData.Emplace_GetRef();
	OutputData.Data = RenderTargetData;

	return true;
}

#undef LOCTEXT_NAMESPACE
