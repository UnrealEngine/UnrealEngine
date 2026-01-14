// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGGenerateLandscapeTextures.h"

#include "PCGComponent.h"
#include "PCGGrassMapUnpackerCS.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "Compute/PCGComputeCommon.h"
#include "Data/PCGLandscapeData.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Data/PCGTextureData.h"
#include "Helpers/PCGHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "DrawDebugHelpers.h"
#include "EngineDefines.h" // For UE_ENABLE_DEBUG_DRAWING
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeGrassType.h"
#include "LandscapeGrassWeightExporter.h"
#include "LandscapeProxy.h"
#include "LandscapeUtils.h"
#include "RenderCaptureInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SystemTextures.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGGenerateLandscapeTextures)

#define LOCTEXT_NAMESPACE "PCGGenerateLanscapeTexturesElement"

namespace PCGGenerateLandscapeTextures
{
	const FName InputPinLabel = TEXT("Landscape");
	const FName GrassTypeOverridesPinLabel = TEXT("Grass Types");
	const FName OutputHeightPinLabel = TEXT("Height");
	const FName OutputGrassMapsPinLabel = TEXT("GrassMaps");

	const FText LandscapeComponentLostError = LOCTEXT("LandscapeComponentLost", "Reference to one or more landscape components lost, grass maps will not be generated.");

	static int32 GTriggerGPUCaptureDispatches = 0;
	static FAutoConsoleVariableRef CVarTriggerGPUCapture(
		TEXT("pcg.GPU.TriggerRenderCaptures.GrassMapGeneration"),
		GTriggerGPUCaptureDispatches,
		TEXT("Trigger GPU captures for this many of the subsequent grass generations."));

#if WITH_EDITOR
	TAutoConsoleVariable<bool> CVarDebugDrawGeneratedComponents(
		TEXT("pcg.Grass.DebugDrawGeneratedComponents"),
		false,
		TEXT("Draws debug boxes around landscapes for which grass maps are generated, colored by the current task ID."));
#endif

	static bool IsTextureFullyStreamedIn(UTexture* InTexture)
	{
		return InTexture &&
#if WITH_EDITOR
			!InTexture->IsDefaultTexture() &&
#endif // WITH_EDITOR
			!InTexture->HasPendingInitOrStreaming() && InTexture->IsFullyStreamedIn();
	}
}

UPCGGenerateLandscapeTexturesSettings::UPCGGenerateLandscapeTexturesSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		bGenerateHeightMap = true;
		bOutputDataForEachSelectedGrassType = true;
	}
}

#if WITH_EDITOR
TArray<FPCGPreConfiguredSettingsInfo> UPCGGenerateLandscapeTexturesSettings::GetPreconfiguredInfo() const
{
	TArray<FPCGPreConfiguredSettingsInfo> PreconfiguredInfo;
	PreconfiguredInfo.Emplace(0, GetDefaultNodeTitle());
	PreconfiguredInfo.Emplace(1, LOCTEXT("GenerateGrassMapsNodeTitle", "Generate Grass Maps"));

	return PreconfiguredInfo;
}
#endif

FString UPCGGenerateLandscapeTexturesSettings::GetAdditionalTitleInformation() const
{
	return (bGenerateHeightMap ? LOCTEXT("GenerateGrassMapsNodeSubtitle_HeightAndGrass", "Height and Grass Maps") : LOCTEXT("GenerateGrassMapsNodeSubtitle_GrassOnly", "Grass Maps")).ToString();
}

void UPCGGenerateLandscapeTexturesSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfigureInfo)
{
	if (PreconfigureInfo.PreconfiguredIndex == 1)
	{
		bGenerateHeightMap = false;
	}
}

TArray<FPCGPinProperties> UPCGGenerateLandscapeTexturesSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;

	// Single landscape only for now. In the future we should iterate over all landscapes and generate grass maps for each.
	FPCGPinProperties& PinProp = PinProperties.Emplace_GetRef(
		PCGGenerateLandscapeTextures::InputPinLabel,
		EPCGDataType::Landscape,
		/*bAllowMultipleConnections=*/true,
		/*bInAllowMultipleData=*/false);
	PinProp.SetRequiredPin();

	if (bOverrideFromInput)
	{
		FPCGPinProperties& GrassTypeOverrides = PinProperties.Emplace_GetRef(PCGGenerateLandscapeTextures::GrassTypeOverridesPinLabel, EPCGDataType::Param);
		GrassTypeOverrides.SetRequiredPin();
	}

	return PinProperties;
}

TArray<FPCGPinProperties> UPCGGenerateLandscapeTexturesSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;

	if (bGenerateHeightMap)
	{
		PinProperties.Emplace(PCGGenerateLandscapeTextures::OutputHeightPinLabel, EPCGDataType::Texture, /*bAllowMultipleConnections=*/true, /*bInAllowMultipleData=*/false);
	}

	if (bOutputTextureArray)
	{
		PinProperties.Emplace(PCGGenerateLandscapeTextures::OutputGrassMapsPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bAllowMultipleConnections=*/true, /*bInAllowMultipleData=*/false);
	}
	else
	{
		PinProperties.Emplace(PCGGenerateLandscapeTextures::OutputGrassMapsPinLabel, EPCGDataType::Texture, /*bAllowMultipleConnections=*/true, /*bInAllowMultipleData=*/true);
	}

	return PinProperties;
}

FPCGElementPtr UPCGGenerateLandscapeTexturesSettings::CreateElement() const
{
	return MakeShared<FPCGGenerateLandscapeTexturesElement>();
}

#if WITH_EDITOR
EPCGChangeType UPCGGenerateLandscapeTexturesSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGGenerateLandscapeTexturesSettings, bOverrideFromInput)
		|| InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGGenerateLandscapeTexturesSettings, bGenerateHeightMap))
	{
		ChangeType |= EPCGChangeType::Structural;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FPCGGenerateLandscapeTexturesContext::~FPCGGenerateLandscapeTexturesContext()
{
	delete LandscapeGrassWeightExporter;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FPCGGenerateLandscapeTexturesContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	if (HeightTextureData)
	{
		Collector.AddReferencedObject(HeightTextureData);
	}

	if (GrassMapTextureArrayData)
	{
		Collector.AddReferencedObject(GrassMapTextureArrayData);
	}

	if (BlackTexture)
	{
		Collector.AddReferencedObject(BlackTexture);
	}

	Collector.AddReferencedObjects(GrassMapTextureDatas);
	Collector.AddReferencedObjects(TexturesToStream);
	Collector.AddReferencedObjects(GrassTypesToExport);
	Collector.AddReferencedObjects(GrassTypesToOutput);
}

void FPCGGenerateLandscapeTexturesElement::GetDependenciesCrc(const FPCGGetDependenciesCrcParams& InParams, FPCGCrc& OutCrc) const
{
	FPCGCrc Crc;
	IPCGElement::GetDependenciesCrc(InParams, Crc);

	// todo_pcg: Technically this could be fancier and hash the set of landscape components that overlap with the generation volume.
	if (const UPCGData* Data = InParams.ExecutionSource ? InParams.ExecutionSource->GetExecutionState().GetSelfData() : nullptr)
	{
		Crc.Combine(Data->GetOrComputeCrc(/*bFullDataCrc=*/false));
	}

	OutCrc = Crc;
}

FPCGContext* FPCGGenerateLandscapeTexturesElement::CreateContext()
{
	return new FPCGGenerateLandscapeTexturesContext();
}

bool FPCGGenerateLandscapeTexturesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGGenerateLandscapeTexturesElement::ExecuteInternal);

	FPCGGenerateLandscapeTexturesContext* Context = static_cast<FPCGGenerateLandscapeTexturesContext*>(InContext);
	check(Context);

	const UPCGGenerateLandscapeTexturesSettings* Settings = Context->GetInputSettings<UPCGGenerateLandscapeTexturesSettings>();
	check(Settings);

	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

	// 1. Select landscape components that overlap the given bounds.
	if (!Context->bLandscapeComponentsFiltered)
	{
		const UPCGLandscapeData* LandscapeData = nullptr;
		for (const FPCGTaggedData& Data : Context->InputData.TaggedData)
		{
			if (const UPCGLandscapeData* InputLandscapeData = Cast<UPCGLandscapeData>(Data.Data))
			{
				if (!LandscapeData)
				{
					LandscapeData = InputLandscapeData;
				}
				else
				{
					PCGLog::LogWarningOnGraph(LOCTEXT("MultipleLandscapesNotSpported", "Multiple landscape data inputs not currently supported, only first will be used."), Context);
				}
			}
		}

		if (!LandscapeData)
		{
			// No input landscape, done.
			return true;
		}

		if (!UE::Landscape::SupportsRuntimeGrassMapGeneration() && (!ExecutionSource->GetExecutionState().GetWorld() || ExecutionSource->GetExecutionState().GetWorld()->IsGameWorld()))
		{
			UE_LOG(LogPCG, Warning, TEXT("Grass map generation is disabled outside of editor worlds. Try enabling the CVar 'grass.GrassMap.AlwaysBuildRuntimeGenerationResources'."));
			return true;
		}

		TArray<FString> SelectedGrassTypes;

		if (!Settings->bOverrideFromInput)
		{
			SelectedGrassTypes = Settings->SelectedGrassTypes;
		}
		else
		{
			const TArray<FPCGTaggedData> OverrideTaggedDatas = InContext->InputData.GetInputsByPin(PCGGenerateLandscapeTextures::GrassTypeOverridesPinLabel);
			TArray<FString> GrassTypeOverrides;

			for (const FPCGTaggedData& OverrideTaggedData : OverrideTaggedDatas)
			{
				if (const UPCGData* OverrideData = OverrideTaggedData.Data)
				{
					const FPCGAttributePropertyInputSelector Selector = Settings->GrassTypesAttribute.CopyAndFixLast(OverrideData);

					if (PCGAttributeAccessorHelpers::ExtractAllValues(OverrideData, Selector, GrassTypeOverrides, InContext))
					{
						SelectedGrassTypes = std::move(GrassTypeOverrides);
					}
					else
					{
						PCGLog::LogWarningOnGraph(LOCTEXT("FailExtractGrassTypeOverrides", "Failed to extract grass type overrides."), InContext);
					}
				}
			}
		}

		// If we're using an inclusion list, initialize the grass types to output to nulls, one for each selection entry. The entries will be replaced as grass types are encountered below.
		const bool bOutputDataForEachSelectedGrassType = !Settings->bExcludeSelectedGrassTypes && Settings->bOutputDataForEachSelectedGrassType;
		if (bOutputDataForEachSelectedGrassType)
		{
			Context->GrassTypesToOutput.SetNum(SelectedGrassTypes.Num());

			Context->OutputIndexToExportIndex.SetNumUninitialized(SelectedGrassTypes.Num());
			FMemory::Memset(Context->OutputIndexToExportIndex.GetData(), -1, Context->OutputIndexToExportIndex.Num() * Context->OutputIndexToExportIndex.GetTypeSize());
		}

		const FBox GenerationBounds = ExecutionSource->GetExecutionState().GetBounds();
		TArray<ULandscapeComponent*> OverlappingComponents;
		TSet<TObjectPtr<ULandscapeGrassType>> ProcessedGrassTypes;

		for (const TSoftObjectPtr<ALandscapeProxy>& LandscapeProxyPtr : LandscapeData->Landscapes)
		{
			ALandscapeProxy* LandscapeProxy = LandscapeProxyPtr.Get();
			if (!LandscapeProxy || !LandscapeProxy->GetLandscapeMaterial())
			{
				continue;
			}

			ALandscape* Landscape = LandscapeProxy->GetLandscapeActor();
			if (!Landscape)
			{
				continue;
			}

			// Grow storage to accommodate new components.
			const int32 NumToReserve = FMath::Min(OverlappingComponents.Num() + LandscapeProxy->LandscapeComponents.Num(), (int32)FPCGGrassMapUnpackerCS::MaxNumLandscapeComponents);
			OverlappingComponents.Reserve(NumToReserve);
			Context->LandscapeComponents.Reserve(NumToReserve);

			if (!Context->Landscape.Get())
			{
				Context->Landscape = Landscape;
			}
			// TODO [jonathan.bard] : The grass map exporter doesn't support landscape components from different landscapes, simply skip those components for now : 
			else if (Context->Landscape.Get() != Landscape)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("LandscapeMismatch", "Encountered multiple landscapes which is not supported at the moment. Only the first landscape will be considered : {0} (current : {1})"), 
					FText::FromString(Context->Landscape->GetActorNameOrLabel()), FText::FromString(Landscape->GetActorNameOrLabel())), Context);
				continue;
			}

			for (int32 ComponentIndex = 0; ComponentIndex < LandscapeProxy->LandscapeComponents.Num(); ++ComponentIndex)
			{
				if (ULandscapeComponent* LandscapeComponent = LandscapeProxy->LandscapeComponents[ComponentIndex])
				{
					// Only generate grass map if there is meaningful overlap with our domain of interest.
					const FBox LandscapeComponentBounds = LandscapeComponent->Bounds.GetBox();
					if (LandscapeComponentBounds.Overlap(GenerationBounds).GetVolume() > UE_KINDA_SMALL_NUMBER)
					{
						if (OverlappingComponents.Num() >= FPCGGrassMapUnpackerCS::MaxNumLandscapeComponents)
						{
							PCGLog::LogWarningOnGraph(LOCTEXT("MaxLandscapeComponentsExceeded", "Too many landscape components overlap the generation domain. Consider partitioning the component onto a smaller grid size."), Context);
							break;
						}

						FString GrassName; // Used in loop but hoisted for efficiency

						for (const TObjectPtr<ULandscapeGrassType>& GrassType : LandscapeComponent->GetGrassTypes())
						{
							if (ProcessedGrassTypes.Contains(GrassType))
							{
								continue;
							}

							ProcessedGrassTypes.Add(GrassType);

							GrassType->GetName(GrassName);
							const int32 IndexInSelection = SelectedGrassTypes.IndexOfByKey(GrassName);
							const bool bIsSelectedLayer = IndexInSelection != INDEX_NONE;

							// Register the grass type if it is included or not excluded.
							if (bIsSelectedLayer != Settings->bExcludeSelectedGrassTypes)
							{
								const int32 SizeBefore = Context->GrassTypesToExport.Num();
								Context->GrassTypesToExport.AddUnique(GrassType);

								// Update grass type lists if this grass type is newly added.
								if (Context->GrassTypesToExport.Num() > SizeBefore)
								{
									if (bOutputDataForEachSelectedGrassType)
									{
										// If we need to follow the prescribed list of grass types, fill in the entry here.
										Context->GrassTypesToOutput[IndexInSelection] = GrassType;
										Context->OutputIndexToExportIndex[IndexInSelection] = Context->GrassTypesToExport.Num() - 1;
									}
									else
									{
										// Otherwise build list of grass types as we encounter them, if they are not filtered out by the include/exclude list.
										Context->GrassTypesToOutput.Add(GrassType);
										Context->OutputIndexToExportIndex.Add(Context->GrassTypesToExport.Num() - 1);
									}
								}
							}
						}

						LandscapeComponent->UpdateGrassTypes();

						Context->LandscapeComponents.Add(LandscapeComponent);
						OverlappingComponents.Add(LandscapeComponent);

						if (Context->LandscapeComponents.Num() == 1)
						{
							Context->TotalLandscapeComponentBounds = LandscapeComponentBounds;

							Context->LandscapeComponentExtent = LandscapeComponent->Bounds.BoxExtent.X * 2.0;
							Context->TexelSizeWorld = Context->LandscapeComponentExtent / static_cast<double>(LandscapeProxy->ComponentSizeQuads);

							if (!ensure(FMath::IsNearlyEqual(LandscapeComponent->Bounds.BoxExtent.X, LandscapeComponent->Bounds.BoxExtent.Y)))
							{
								return true;
							}

							if (!ensure(Context->LandscapeComponentExtent > 0.0))
							{
								return true;
							}
						}
						else
						{
							Context->TotalLandscapeComponentBounds += LandscapeComponentBounds;

							// Currently assuming all landscape have the same extents.
							ensure(FMath::IsNearlyEqual(Context->LandscapeComponentExtent, LandscapeComponent->Bounds.BoxExtent.X * 2.0));
						}

	#if WITH_EDITOR
						if (PCGGenerateLandscapeTextures::CVarDebugDrawGeneratedComponents.GetValueOnGameThread())
						{
							DrawDebugBox(ExecutionSource->GetExecutionState().GetWorld(),
								LandscapeComponentBounds.GetCenter(),
								LandscapeComponentBounds.GetExtent(),
								FColor::MakeRandomSeededColor(Context->TaskId),
								/*bPersistentLines=*/false,
								/*LifeTime=*/3.0f);
						}
	#endif
					}
				}
			}
		}

		if (!Context->Landscape.Get() || Context->LandscapeComponents.IsEmpty() || (Context->GrassTypesToOutput.IsEmpty() && !Settings->bGenerateHeightMap))
		{
			return true;
		}

		Context->bLandscapeComponentsFiltered = true;
	}

	// 2. Wait for landscape components to be ready for grass map rendering.
	if (!Context->bTextureStreamingRequested)
	{
		if (const UWorld* World = ExecutionSource->GetExecutionState().GetWorld())
		{
			for (TWeakObjectPtr<ULandscapeComponent> LandscapeComponentWeak : Context->LandscapeComponents)
			{
				if (ULandscapeComponent* LandscapeComponent = LandscapeComponentWeak.Get())
				{
					// Make list of textures to stream before generating.
					if (UTexture* HeightMap = LandscapeComponent->GetHeightmap())
					{
						Context->TexturesToStream.Add(HeightMap);
					}

					if (Context->GrassTypesToOutput.Num() > 0)
					{
						const ERHIFeatureLevel::Type FeatureLevel = World->GetFeatureLevel();
						for (UTexture2D* WeightmapTexture : LandscapeComponent->GetRenderedWeightmapTexturesForFeatureLevel(FeatureLevel))
						{
							if (WeightmapTexture)
							{
								Context->TexturesToStream.Add(WeightmapTexture);
							}
						}
					}
				}
			}

			for (UTexture* Texture : Context->TexturesToStream)
			{
				Texture->bForceMiplevelsToBeResident = true;
			}
		}

		Context->bTextureStreamingRequested = true;
	}

	if (!Context->bReadyToRender)
	{
		bool bAllReady = true;

		for (TWeakObjectPtr<ULandscapeComponent> LandscapeComponentWeak : Context->LandscapeComponents)
		{
			ULandscapeComponent* LandscapeComponent = LandscapeComponentWeak.Get();
			if (!LandscapeComponent)
			{
				PCGLog::LogErrorOnGraph(PCGGenerateLandscapeTextures::LandscapeComponentLostError, InContext);
				return true;
			}

			bAllReady &= LandscapeComponent->CanRenderGrassMap();
		}

		if (bAllReady)
		{
			for (UTexture* Texture : Context->TexturesToStream)
			{
				const bool bStreamedIn = PCGGenerateLandscapeTextures::IsTextureFullyStreamedIn(Texture);
				bAllReady &= bStreamedIn;

				if (!bStreamedIn)
				{
					UE_LOG(LogPCG, Verbose, TEXT("Waiting for landscape texture '%s' to stream in."), *Texture->GetName());
					break;
				}
			}
		}
		
		if (!bAllReady)
		{
#if UE_ENABLE_DEBUG_DRAWING
			if (PCGSystemSwitches::CVarPCGDebugDrawGeneratedCells.GetValueOnGameThread())
			{
				FColor DebugColor = FColor::Yellow;
				PCGHelpers::DebugDrawGenerationVolume(InContext, &DebugColor);
			}
#endif

			// Sleep until next frame, no use spinning on this.
			Context->bIsPaused = true;
			FPCGModule::GetPCGModuleChecked().ExecuteNextTick([ContextHandle = InContext->GetOrCreateHandle()]()
			{
				if (TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin())
				{
					if (FPCGContext* ContextPtr = SharedHandle->GetContext())
					{
						ContextPtr->bIsPaused = false;
					}
				}
			});

			return false;
		}

		Context->bReadyToRender = true;
	}

	// 3. Schedule grass map generation.
	if (!Context->bGenerationScheduled)
	{
		ALandscape* Landscape = Context->Landscape.IsValid() ? Context->Landscape.Get() : nullptr;
		if (!Landscape)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("LandscapeProxyLost", "Reference to landscape proxy actor lost, grass maps will not be generated."), InContext);
			return true;
		}

		const FVector LandscapeGridScale = Landscape->GetRootComponent()->GetRelativeScale3D();
		const double LandscapeZ = Landscape->GetRootComponent()->GetRelativeLocation().Z;

		TArray<ULandscapeComponent*> LandscapeComponents;
		TArray<FIntVector2> LandscapeTileCoords;
		LandscapeComponents.Reserve(Context->LandscapeComponents.Num());
		// Sister array that stores the global identifier for a landscape component so that we can query info about this component in the grass map exporter
		TArray<FIntPoint> LandscapeComponentKeys;
		LandscapeComponentKeys.Reserve(Context->LandscapeComponents.Num());

		for (TWeakObjectPtr<ULandscapeComponent> LandscapeComponentPtr : Context->LandscapeComponents)
		{
			ULandscapeComponent* LandscapeComponent = LandscapeComponentPtr.IsValid() ? LandscapeComponentPtr.Get() : nullptr;

			if (!LandscapeComponent)
			{
				PCGLog::LogErrorOnGraph(PCGGenerateLandscapeTextures::LandscapeComponentLostError, InContext);
				return true;
			}

			LandscapeComponents.Add(LandscapeComponent);

			// Landscape components are not ordered, so store a 2d index of each component within the grass map.
			// TODO could likely sort the LandscapeComponents array so the order is known and no indices need looking up.
			LandscapeTileCoords.Add(FIntVector2(
				(LandscapeComponent->Bounds.Origin.X - Context->TotalLandscapeComponentBounds.Min.X) / Context->LandscapeComponentExtent,
				(LandscapeComponent->Bounds.Origin.Y - Context->TotalLandscapeComponentBounds.Min.Y) / Context->LandscapeComponentExtent));
			LandscapeComponentKeys.Add(LandscapeComponent->GetComponentKey());
		}

		UE::Landscape::Grass::EGrassWeightExporterFlags Flags = UE::Landscape::Grass::EGrassWeightExporterFlags::None;
		if (!Context->GrassTypesToExport.IsEmpty())
		{
			Flags |= UE::Landscape::Grass::EGrassWeightExporterFlags::NeedsGrassmap;
		}
		if (Settings->bGenerateHeightMap)
		{
			Flags |= UE::Landscape::Grass::EGrassWeightExporterFlags::NeedsHeightmap;
		}

		Context->LandscapeGrassWeightExporter = new FLandscapeGrassWeightExporter(
			Landscape, 
			LandscapeComponents,
			Flags,
			Context->GrassTypesToExport,
			/*InRequestedHeightMips = */{});

		const FIntPoint& OutputTextureSize = Context->LandscapeGrassWeightExporter->GetTargetSize();
		const int32 Max2DTextureDimension = GetMax2DTextureDimension();

		if (OutputTextureSize.X < 1 || OutputTextureSize.X > Max2DTextureDimension || OutputTextureSize.Y < 1 || OutputTextureSize.Y > Max2DTextureDimension)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InvalidTextureSize", "Invalid output texture size ({0}, {1}), cannot exceed ({2}, {2}). Consider partitioning the component onto a smaller grid size."), OutputTextureSize.X, OutputTextureSize.Y, Max2DTextureDimension), InContext);
			return true;
		}

		const int32 ComponentSizeQuads = Landscape->ComponentSizeQuads;
		const double QuadSizeWorld = Context->LandscapeComponentExtent / ComponentSizeQuads;
		// Each corner of a quad in the landscape corresponds to one texel in the grass map. 
		const uint32 LandscapeComponentResolution = ComponentSizeQuads + 1;
		// Internal boundaries between components in the output share a row/column, so these are dropped to get a correct world space output.
		const FVector TotalLandscapeComponentExtent = Context->TotalLandscapeComponentBounds.GetExtent() * 2;
		const uint32 NumTilesX = FMath::RoundToInt(TotalLandscapeComponentExtent.X / Context->LandscapeComponentExtent);
		const uint32 NumTilesY = FMath::RoundToInt(TotalLandscapeComponentExtent.Y / Context->LandscapeComponentExtent);
		const FIntPoint FullExportResolution((LandscapeComponentResolution - 1u)* NumTilesX + 1u, (LandscapeComponentResolution - 1u)* NumTilesY + 1u);

		FIntPoint WindowStart, WindowEnd;

		const FBox CellBounds = Context->ExecutionSource->GetExecutionState().GetBounds();
		const FBox& TotalBounds = Context->TotalLandscapeComponentBounds;

		UE_LOG(LogPCG, Verbose, TEXT("PCGUnpackGrassMap: %s, Cell bounds (%.2f, %.2f -> %.2f, %.2f), Total bounds (%.2f, %.2f -> %.2f, %.2f), efficiency %.2f"),
			*Context->GetExecutionSourceName(),
			CellBounds.Min.X, CellBounds.Min.Y, CellBounds.Max.X, CellBounds.Max.Y,
			TotalBounds.Min.X, TotalBounds.Min.Y, TotalBounds.Max.X, TotalBounds.Max.Y,
			(CellBounds.Max.X - CellBounds.Min.X)* (CellBounds.Max.Y - CellBounds.Min.Y) / ((TotalBounds.Max.X - TotalBounds.Min.X) * (TotalBounds.Max.Y - TotalBounds.Min.Y)));

		WindowStart.X = FMath::Clamp(FMath::Floor((CellBounds.Min.X - TotalBounds.Min.X) / QuadSizeWorld), 0, FullExportResolution.X - 1);
		WindowStart.Y = FMath::Clamp(FMath::Floor((CellBounds.Min.Y - TotalBounds.Min.Y) / QuadSizeWorld), 0, FullExportResolution.Y - 1);
		WindowEnd.X = FMath::Clamp(FMath::CeilToInt((CellBounds.Max.X - TotalBounds.Min.X) / QuadSizeWorld), WindowStart.X, FullExportResolution.X - 1);
		WindowEnd.Y = FMath::Clamp(FMath::CeilToInt((CellBounds.Max.Y - TotalBounds.Min.Y) / QuadSizeWorld), WindowStart.Y, FullExportResolution.Y - 1);

		const FIntPoint OutputResolution(WindowEnd.X - WindowStart.X + 1, WindowEnd.Y - WindowStart.Y + 1);

		UE_LOG(LogPCG, Verbose, TEXT("PCGUnpackGrassMap: %s, Export resolution %s, Window %s -> %s, Window proportion %.2f"),
			*Context->GetExecutionSourceName(),
			*FullExportResolution.ToString(),
			*WindowStart.ToString(),
			*WindowEnd.ToString(),
			(OutputResolution.X* OutputResolution.Y) / double(FullExportResolution.X * FullExportResolution.Y));

		FBox OutputBounds;
		OutputBounds.Min.X = Context->TotalLandscapeComponentBounds.Min.X + WindowStart.X * QuadSizeWorld;
		OutputBounds.Min.Y = Context->TotalLandscapeComponentBounds.Min.Y + WindowStart.Y * QuadSizeWorld;
		OutputBounds.Max.X = OutputBounds.Min.X + (OutputResolution.X - 1) * QuadSizeWorld; // -1 because resolution is verts, not quads (so discard last col/row)
		OutputBounds.Max.Y = OutputBounds.Min.Y + (OutputResolution.Y - 1) * QuadSizeWorld;
		OutputBounds.Min.Z = Context->TotalLandscapeComponentBounds.Min.Z;
		OutputBounds.Max.Z = Context->TotalLandscapeComponentBounds.Max.Z;

		// Dilate the horizontal extents by half a texel in both X and Y. This will place the texel centers on the vert grid.
		OutputBounds.Min.X -= QuadSizeWorld / 2.0;
		OutputBounds.Min.Y -= QuadSizeWorld / 2.0;
		OutputBounds.Max.X += QuadSizeWorld / 2.0;
		OutputBounds.Max.Y += QuadSizeWorld / 2.0;

		Context->OutputTextureTransform = FTransform(FQuat::Identity, OutputBounds.GetCenter(), OutputBounds.GetExtent());

		UE::RenderCommandPipe::FSyncScope SyncScope;

		RenderCaptureInterface::FScopedCapture RenderCapture(PCGGenerateLandscapeTextures::GTriggerGPUCaptureDispatches > 0, TEXT("PCGLandscapeGrassmapCapture"));
		PCGGenerateLandscapeTextures::GTriggerGPUCaptureDispatches = FMath::Max(PCGGenerateLandscapeTextures::GTriggerGPUCaptureDispatches - 1, 0);
		
		TWeakPtr<FPCGContextHandle> ContextHandle = Context->GetOrCreateHandle();

		ENQUEUE_RENDER_COMMAND(PCGGenerateGrassMaps)(
			[ ContextHandle
			, LandscapeComponentExtent=Context->LandscapeComponentExtent
			, LandscapeTileCoords = MoveTemp(LandscapeTileCoords)
			, LandscapeComponentKeys = MoveTemp(LandscapeComponentKeys)
			, OutputIndexToExportIndex = MoveTemp(Context->OutputIndexToExportIndex)
			, LandscapeComponentResolution
			, LandscapeGridScale
			, LandscapeZ
			, bGenerateHeightMap = Settings->bGenerateHeightMap
			, NumTilesX
			, NumTilesY
			, OutputResolution
			, WindowStart
			, WindowEnd](FRHICommandListImmediate& RHICmdList)
		{
			LLM_SCOPE_BYTAG(PCG);

			FPCGContext::FSharedContext<FPCGGenerateLandscapeTexturesContext> SharedContext(ContextHandle);
			FPCGGenerateLandscapeTexturesContext* Context = SharedContext.Get();
			if (!Context)
			{
				return;
			}

			FRDGBuilder GraphBuilder(RHICmdList);

			FRDGTextureDesc GrassMapTextureDesc = FRDGTextureDesc::Create2D(
				Context->LandscapeGrassWeightExporter->GetTargetSize(),
				PF_B8G8R8A8,
				FClearValueBinding(),
				ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource);

			FRDGTextureRef GrassMapTexture = GraphBuilder.CreateTexture(GrassMapTextureDesc, TEXT("PCGLandscapeGrassMapRenderTarget"));
			FRDGTextureSRVRef GrassMapTextureSRV = GraphBuilder.CreateSRV(GrassMapTexture);

			// Generate grass maps. All will be generated to a single texture.
			Context->LandscapeGrassWeightExporter->RenderLandscapeComponentToTexture_RenderThread(GraphBuilder, GrassMapTexture);

			// Must have at least one slice to be a valid resource.
			const uint32 NumOutputSlices = FMath::Max(Context->GrassTypesToOutput.Num(), 1);

			FRDGTextureDesc GrassHeightMapDesc = FRDGTextureDesc::Create2D(
				bGenerateHeightMap ? OutputResolution : FIntPoint(1, 1), // No default system texture usable for UAV, so always create but with 1x1 resolution
				PF_R32_FLOAT,
				FClearValueBinding(),
				ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV);

			FRDGTextureRef GrassHeightMap = GraphBuilder.CreateTexture(GrassHeightMapDesc, TEXT("PCGLandscapeHeightMapUnpacked"));
			FRDGTextureUAVRef GrassHeightMapUAV = GraphBuilder.CreateUAV(GrassHeightMap);

			// Output texture is array of textures, one per grass map.
			FRDGTextureDesc GrassMapDesc = FRDGTextureDesc::Create2DArray(
				OutputResolution,
				PF_G8,
				FClearValueBinding(),
				ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV,
				NumOutputSlices);

			FRDGTextureRef GrassMap = GraphBuilder.CreateTexture(GrassMapDesc, TEXT("PCGLandscapeGrassMapUnpacked"));
			FRDGTextureUAVRef GrassMapUAV = GraphBuilder.CreateUAV(GrassMap);

			// Unpack the generated results to simple world aligned textures.
			FPCGGrassMapUnpackerCS::FParameters* Parameters = GraphBuilder.AllocParameters<FPCGGrassMapUnpackerCS::FParameters>();
			Parameters->InPackedGrassMaps = GrassMapTextureSRV;
			Parameters->OutUnpackedGrassMaps = GrassMapUAV;
			Parameters->OutUnpackedHeight = GrassHeightMapUAV;
			Parameters->InNumTiles = FUintVector2(NumTilesX, NumTilesY);
			Parameters->InLandscapeGridScale = static_cast<FVector3f>(LandscapeGridScale);
			Parameters->InLandscapeLocationZ = static_cast<float>(LandscapeZ);
			Parameters->InLandscapeComponentResolution = LandscapeComponentResolution;
			Parameters->InOutputHeight = bGenerateHeightMap ? 1u : 0u;
			Parameters->InWindow = FUintVector4(WindowStart.X, WindowStart.Y, WindowEnd.X, WindowEnd.Y);
			Parameters->InNumExportedGrassTypes = Context->GrassTypesToExport.Num();

			// Initialize to invalid component indices.
			for (int Index = 0; Index < FPCGGrassMapUnpackerCS::MaxNumLandscapeComponents; ++Index)
			{
				Parameters->InLinearTileIndexToComponentIndex[Index].X = -1;
			}

			// Now write component mapping.
			check(LandscapeTileCoords.Num() <= FPCGGrassMapUnpackerCS::MaxNumLandscapeComponents);
			for (int Index = 0; Index < LandscapeTileCoords.Num(); ++Index)
			{
				const int32 LinearTileIndex = LandscapeTileCoords[Index].Y * NumTilesX + LandscapeTileCoords[Index].X;
				check((LinearTileIndex >= 0) && (LinearTileIndex < FPCGGrassMapUnpackerCS::MaxNumLandscapeComponents));
				Parameters->InLinearTileIndexToComponentIndex[LinearTileIndex].X = Index;
			}
			check(LandscapeTileCoords.Num() == LandscapeComponentKeys.Num());

			FRDGBufferRef ComponentHeightOffsetsBuffer;
			if (bGenerateHeightMap)
			{
				// X offset for where to find each component's height data in the grass texture (always in the .xy channels)
				TArray<int32> ComponentHeightOffsets;
				ComponentHeightOffsets.Reserve(LandscapeComponentKeys.Num());
				for (int ComponentIndex = 0; ComponentIndex < LandscapeComponentKeys.Num(); ++ComponentIndex)
				{
					TValueOrError<FIntRect /*OutputRect*/, FLandscapeGrassWeightExporter_RenderThread::EHeightmapTextureInfoError> TextureInfo = 
						Context->LandscapeGrassWeightExporter->GetTextureInfoForHeight(LandscapeComponentKeys[ComponentIndex]);
					// Not supposed to fail : 
					checkf(!TextureInfo.HasError(), TEXT("Failed to retrieve height map info on component %s : reason : %i"), *LandscapeComponentKeys[ComponentIndex].ToString(), TextureInfo.GetError()); 
					ComponentHeightOffsets.Add(TextureInfo.GetValue().Min.X);
				}
				check(ComponentHeightOffsets.Num() == LandscapeComponentKeys.Num());
				ComponentHeightOffsetsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("PCGGenerateLandscapeTexturesComponentHeightOffsets"), ComponentHeightOffsets);
			}
			else
			{
				ComponentHeightOffsetsBuffer = GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(int32));
			}
			Parameters->InComponentHeightOffsets = GraphBuilder.CreateSRV(ComponentHeightOffsetsBuffer);

			FRDGBufferRef ComponentGrassmapOffsetAndChannelsBuffer;
			if (!Context->GrassTypesToExport.IsEmpty())
			{
				// For each component, for each grass type, X offset for where to find the grass data in the grass texture (.x) and on which channel (.y)
				//  It's possible a grass map is absent from a given component, in which case, the offset and channel will be set to -1
				TArray<FIntVector2> ComponentGrassmapOffsetAndChannels;
				ComponentGrassmapOffsetAndChannels.Reserve(LandscapeComponentKeys.Num() * Context->GrassTypesToExport.Num());
				for (int32 ComponentIndex = 0; ComponentIndex < LandscapeComponentKeys.Num(); ++ComponentIndex)
				{
					for (int32 GrassmapIndex = 0; GrassmapIndex < Context->GrassTypesToExport.Num(); ++GrassmapIndex)
					{
						FIntVector2& ComponentGrassmapOffsetAndChannel = ComponentGrassmapOffsetAndChannels.Add_GetRef(FIntVector2(-1, -1));

						TValueOrError<TPair<FIntRect /*OutputRect*/, uint8 /*ChannelIndex*/>, FLandscapeGrassWeightExporter_RenderThread::EGrassmapTextureInfoError> TextureInfo =
							Context->LandscapeGrassWeightExporter->GetTextureInfoForGrass(LandscapeComponentKeys[ComponentIndex], Context->GrassTypesToExport[GrassmapIndex]);
						if (TextureInfo.HasError())
						{
							// It can fail, but only if that's because the grass map is absent from this component
							checkf(TextureInfo.GetError() == FLandscapeGrassWeightExporter_RenderThread::EGrassmapTextureInfoError::InvalidGrassType,
								TEXT("Failed to retrieve grass map info on component %s : reason : %i"), *LandscapeComponentKeys[ComponentIndex].ToString(), TextureInfo.GetError());
						}
						else
						{
							TPair<FIntRect /*OutputRect*/, uint8 /*ChannelIndex*/> TextureInfoValue = TextureInfo.GetValue();
							check((TextureInfoValue.Value >= 0) && (TextureInfoValue.Value < 4));
							ComponentGrassmapOffsetAndChannel =	FIntVector2(TextureInfoValue.Key.Min.X, static_cast<int32>(TextureInfoValue.Value));
						}
					}
				}
				check(ComponentGrassmapOffsetAndChannels.Num() == LandscapeComponentKeys.Num() * Context->GrassTypesToExport.Num());
				ComponentGrassmapOffsetAndChannelsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("PCGGenerateLandscapeTexturesComponentGrassmapOffsetAndChannels"), ComponentGrassmapOffsetAndChannels);
			}
			else
			{
				ComponentGrassmapOffsetAndChannelsBuffer = GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FIntVector2));;
			}
			Parameters->InComponentGrassmapOffsetAndChannels = GraphBuilder.CreateSRV(ComponentGrassmapOffsetAndChannelsBuffer);

			FRDGBufferRef OutputIndexToExportIndexBuffer;
			if (!OutputIndexToExportIndex.IsEmpty())
			{
				OutputIndexToExportIndexBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("PCGGenerateLandscapeTexturesOutputIndexToExportIndex"), OutputIndexToExportIndex);
			}
			else
			{
				OutputIndexToExportIndexBuffer = GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(int32));
			}
			Parameters->InOutputIndexToExportIndex = GraphBuilder.CreateSRV(OutputIndexToExportIndexBuffer);

			TShaderMapRef<FPCGGrassMapUnpackerCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
			const int GroupCountX = FMath::DivideAndRoundUp<int>(OutputResolution.X, FPCGGrassMapUnpackerCS::ThreadGroupDim);
			const int GroupCountY = FMath::DivideAndRoundUp<int>(OutputResolution.Y, FPCGGrassMapUnpackerCS::ThreadGroupDim);
			const int GroupCountZ = NumOutputSlices;

			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PCGUnpackGrassMap"), ERDGPassFlags::Compute, Shader, Parameters, FIntVector(GroupCountX, GroupCountY, GroupCountZ));

			UE_LOG(LogPCG, Verbose, TEXT("PCGUnpackGrassMap: %s, Components %d, OutputResolution %s, OutputSlices %u"),
				*Context->GetExecutionSourceName(), LandscapeTileCoords.Num(), *OutputResolution.ToString(), NumOutputSlices);

			// Export the output textures so they can be used downstream.
			TRefCountPtr<IPooledRenderTarget> HeightsExported;
			if (bGenerateHeightMap)
			{
				HeightsExported = GraphBuilder.ConvertToExternalTexture(GrassHeightMap);
				GraphBuilder.SetTextureAccessFinal(GrassHeightMap, ERHIAccess::SRVCompute);
			}

			TRefCountPtr<IPooledRenderTarget> GrassMapExported = GraphBuilder.ConvertToExternalTexture(GrassMap);
			GraphBuilder.SetTextureAccessFinal(GrassMap, ERHIAccess::SRVCompute);

			GraphBuilder.Execute();

			// Pass exported buffer back to game thread and wake up this element.
			ExecuteOnGameThread(UE_SOURCE_LOCATION, [ContextHandle, HeightsExported, GrassMapExported]()
			{
				LLM_SCOPE_BYTAG(PCG);

				FPCGContext::FSharedContext<FPCGGenerateLandscapeTexturesContext> SharedContext(ContextHandle);
				if (FPCGGenerateLandscapeTexturesContext* Context = SharedContext.Get())
				{
					Context->HeightHandle = HeightsExported;
					Context->GrassMapHandle = GrassMapExported;
					Context->bIsPaused = false;
				}
			});
		});

		Context->bGenerationScheduled = true;

		// Render command will wake this task up after completing.
		Context->bIsPaused = true;

		return false;
	}

	// 4. Initialize texture data objects.

	if (Settings->bGenerateHeightMap && !Context->HeightTextureData)
	{
		Context->HeightTextureData = FPCGContext::NewObject_AnyThread<UPCGTextureData>(Context);
	}

	if (!Context->bCreatedOutputGrassTextures)
	{
		if (Settings->bOutputTextureArray)
		{
			Context->GrassMapTextureArrayData = FPCGContext::NewObject_AnyThread<UPCGTexture2DArrayData>(Context);
		}
		else
		{
			// Create the texture data objects if they haven't been created already. There should be one per selected grass type.
			for (int DataIndex = 0; DataIndex < Context->GrassTypesToOutput.Num(); ++DataIndex)
			{
				Context->GrassMapTextureDatas.Add(FPCGContext::NewObject_AnyThread<UPCGTextureData>(Context));
			}
		}

		Context->bCreatedOutputGrassTextures = true;
	}

	if (!Context->GrassMapHandle.IsValid() && !Context->HeightHandle.IsValid())
	{
		return true;
	}

	bool bAllTexturesInitialized = true;

	if (Context->HeightHandle)
	{
		check(Context->HeightTextureData);
		bAllTexturesInitialized &= Context->HeightTextureData->Initialize(Context->HeightHandle, /*TextureIndex=*/0, Context->OutputTextureTransform, Settings->bSkipReadbackToCPU);
	}

	if (Context->GrassMapHandle)
	{
		if (Settings->bOutputTextureArray)
		{
			FPCGTexture2DArrayDataInitParams InitParams;
			InitParams.Transform = Context->OutputTextureTransform;

			bAllTexturesInitialized &= Context->GrassMapTextureArrayData->Initialize(Context->GrassMapHandle, InitParams);
		}
		else
		{
			for (int DataIndex = 0; DataIndex < Context->GrassTypesToOutput.Num(); ++DataIndex)
			{
				check(Context->GrassMapTextureDatas.IsValidIndex(DataIndex));
				UPCGTextureData* TextureData = Context->GrassMapTextureDatas[DataIndex];
				check(TextureData);

				const int32 ExportIndex = Context->GrassTypesToOutput[DataIndex] ? Context->GrassTypesToExport.IndexOfByKey(Context->GrassTypesToOutput[DataIndex]) : INDEX_NONE;

				if (ExportIndex != INDEX_NONE)
				{
					// Poll initialize (fine to be called even when initialization was already complete).
					bAllTexturesInitialized &= TextureData->Initialize(
						Context->GrassMapHandle,
						/*TextureIndex=*/DataIndex,
						Context->OutputTextureTransform,
						Settings->bSkipReadbackToCPU);
				}
				else
				{
					if (!Context->BlackTexture)
					{
						// Expectation is this case should be rare, and black texture generally always loaded.
						Context->BlackTexture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
					}

					bAllTexturesInitialized &= TextureData->Initialize(
						Context->BlackTexture,
						/*TextureIndex=*/0,
						Context->OutputTextureTransform,
						Settings->bSkipReadbackToCPU);
				}
			}
		}
	}

	if (!bAllTexturesInitialized)
	{
		// Initialization not complete. Could be waiting on async texture processing or for GPU readback. Sleep until next frame.
		// TODO: Ideally we do lazy readback on texture data in the future so we don't have to read it back to CPU unless it's needed.
		Context->bIsPaused = true;
		FPCGModule::GetPCGModuleChecked().ExecuteNextTick([ContextHandle = Context->GetOrCreateHandle()]()
		{
			FPCGContext::FSharedContext<FPCGGenerateLandscapeTexturesContext> SharedContext(ContextHandle);
			if (FPCGGenerateLandscapeTexturesContext* ContextPtr = SharedContext.Get())
			{
				ContextPtr->bIsPaused = false;
			}
		});

		return false;
	}

#if WITH_EDITOR
	if ((Context->HeightTextureData || Context->GrassMapTextureArrayData || !Context->GrassMapTextureDatas.IsEmpty()) && !Settings->bSkipReadbackToCPU)
	{
		if (!Settings->bSkipReadbackToCPU && Context->Node && Context->GetStack() && Context->ExecutionSource.IsValid())
		{
			Context->ExecutionSource->GetExecutionState().GetInspection().NotifyGPUToCPUReadback(Context->Node, Context->GetStack());
		}
	}
#endif // WITH_EDITOR

	// 5. Emit texture data objects.
	if (Context->HeightTextureData)
	{
		if (Context->HeightTextureData->IsSuccessfullyInitialized())
		{
			FPCGTaggedData& OutTaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
			OutTaggedData.Data = Context->HeightTextureData;
			OutTaggedData.Pin = PCGGenerateLandscapeTextures::OutputHeightPinLabel;
		}
		else
		{
			PCGE_LOG(Warning, LogOnly, LOCTEXT("HeightTextureInitFailed", "Data could not be retrieved for height texture, initialization failed."));
		}
	}

	if (Settings->bOutputTextureArray)
	{
		FPCGTaggedData& OutTaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
		OutTaggedData.Pin = PCGGenerateLandscapeTextures::OutputGrassMapsPinLabel;
		OutTaggedData.Data = Context->GrassMapTextureArrayData;
	}
	else
	{
		for (int DataIndex = 0; DataIndex < Context->GrassTypesToOutput.Num(); ++DataIndex)
		{
			check(Context->GrassMapTextureDatas.IsValidIndex(DataIndex));
			UPCGTextureData* TextureData = Context->GrassMapTextureDatas[DataIndex];
			check(TextureData);

			if (!TextureData->IsSuccessfullyInitialized())
			{
				PCGE_LOG(Warning, LogOnly, LOCTEXT("TextureInitFailed", "Data could not be retrieved for this texture, initialization failed."));
				continue;
			}

			FPCGTaggedData& OutTaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
			OutTaggedData.Pin = PCGGenerateLandscapeTextures::OutputGrassMapsPinLabel;
			OutTaggedData.Data = TextureData;

			FString GrassTypeName = TEXT("");

			if (ULandscapeGrassType* GrassType = Context->GrassTypesToOutput[DataIndex].Get())
			{
				GrassType->GetName(GrassTypeName);
			}

			if (!GrassTypeName.IsEmpty())
			{
				OutTaggedData.Tags.Add(PCGComputeHelpers::GetPrefixedDataLabel(GrassTypeName));
			}
			else if (!Settings->bExcludeSelectedGrassTypes && Settings->SelectedGrassTypes.IsValidIndex(DataIndex))
			{
				// We are using inclusion list, look up name
				OutTaggedData.Tags.Add(PCGComputeHelpers::GetPrefixedDataLabel(Settings->SelectedGrassTypes[DataIndex]));
			}
			else
			{
				PCGE_LOG(Warning, LogOnly, LOCTEXT("MissingGrassName",
					"Grass type name was missing, data could not be labeled. Make sure all GrassTypes in your landscape material have an asset associated."));
			}
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
