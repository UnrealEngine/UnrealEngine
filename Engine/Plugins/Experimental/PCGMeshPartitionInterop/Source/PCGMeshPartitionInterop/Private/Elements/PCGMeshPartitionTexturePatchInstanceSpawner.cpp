// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMeshPartitionTexturePatchInstanceSpawner.h"

#include "PCGMeshPartitionInteropModule.h" // LogPCGMegaMeshInterop
#include "Data/PCGTexturePatchChannelData.h"
#include "Data/PCGTextureData.h"
#include "Engine/Texture2D.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#if WITH_EDITOR
#include "Data/PCGBasePointData.h"
#include "GameFramework/Actor.h"
#include "MeshPartition.h"
#include "MeshPartitionPCGUtils.h"
#include "Modifiers/MeshPartitionInstancedTexturePatchModifier.h"
#include "PCGGraphExecutionStateInterface.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshPartitionTexturePatchInstanceSpawner)

#define LOCTEXT_NAMESPACE "PCGMeshPartitionTexturePatchInstanceSpawner"

namespace UE::MeshPartition
{
namespace PCGTexturePatchInstanceSpawnerLocals
{
	static const FName ChannelsLabel = TEXT("Channels");
	static const FName HeightTextureObjectName = TEXT("HeightTexture");
	static const FName WeightTextureObjectName = TEXT("WeightTexture");

	/** Channel/readback/texture index of the height channel. Weight channel i is at 1 + i. */
	static constexpr int32 HeightIndex = 0;

#if WITH_EDITOR
	/** Describes a channel in logs. */
	FText GetChannelDisplayName(const UPCGTexturePatchChannelData& InChannel)
	{
		return InChannel.GetChannelType() == EPCGTexturePatchChannelType::Height
			? LOCTEXT("HeightChannelDisplayName", "the height channel")
			: FText::Format(LOCTEXT("WeightChannelDisplayName", "weight channel '{0}'"), FText::FromName(InChannel.GetWeightChannelName()));
	}

	/**
	 * Gathers the channels of the 'Channels' pin into OutChannels: the height channel first (null if there is none), then the weight channels.
	 * Extra height channels and unnamed weight channels are ignored with a warning. Several channels can write the same weight channel: they are
	 * applied in order, each blending over the result of the previous ones.
	 */
	void GatherChannels(FPCGContext* InContext, TArray<TObjectPtr<const UPCGTexturePatchChannelData>>& OutChannels)
	{
		const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(ChannelsLabel);

		OutChannels.Reset(1 + Inputs.Num());
		OutChannels.Add(nullptr);

		for (const FPCGTaggedData& Input : Inputs)
		{
			const UPCGTexturePatchChannelData* Channel = Cast<const UPCGTexturePatchChannelData>(Input.Data);
			if (!Channel)
			{
				continue;
			}

			if (!Channel->GetTextureData())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("ChannelWithoutTexture", "Ignored {0}, which has no texture."), GetChannelDisplayName(*Channel)), InContext);
				continue;
			}

			if (Channel->GetChannelType() == EPCGTexturePatchChannelType::Height)
			{
				if (OutChannels[HeightIndex])
				{
					PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("DuplicateHeightChannel", "Multiple height channels on pin '{0}', only the first one is used."), FText::FromName(ChannelsLabel)), InContext);
					continue;
				}

				OutChannels[HeightIndex] = Channel;
				continue;
			}

			if (Channel->GetWeightChannelName().IsNone())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("UnnamedWeightChannel", "Ignored a weight channel on pin '{0}' that has no weight channel name."), FText::FromName(ChannelsLabel)), InContext);
				continue;
			}

			OutChannels.Add(Channel);
		}
	}

	ETexturePatchBlendMode ToBlendMode(EPCGTexturePatchBlendMode InMode)
	{
		switch (InMode)
		{
		case EPCGTexturePatchBlendMode::Additive: return ETexturePatchBlendMode::Additive;
		case EPCGTexturePatchBlendMode::Min:      return ETexturePatchBlendMode::Min;
		case EPCGTexturePatchBlendMode::Max:      return ETexturePatchBlendMode::Max;
		case EPCGTexturePatchBlendMode::Set:
		default:                                  return ETexturePatchBlendMode::Set;
		}
	}

	ETexturePatchAlphaMode ToAlphaMode(EPCGTexturePatchAlphaMode InMode)
	{
		switch (InMode)
		{
		case EPCGTexturePatchAlphaMode::AlwaysOne:        return ETexturePatchAlphaMode::AlwaysOne;
		case EPCGTexturePatchAlphaMode::ThisAlphaChannel: return ETexturePatchAlphaMode::ThisAlphaChannel;
		case EPCGTexturePatchAlphaMode::SelfMask:
		default:                                          return ETexturePatchAlphaMode::SelfMask;
		}
	}

	ETexturePatchFalloffMode ToFalloffMode(EPCGTexturePatchFalloffMode InMode)
	{
		return InMode == EPCGTexturePatchFalloffMode::Linear ? ETexturePatchFalloffMode::Linear : ETexturePatchFalloffMode::Smooth;
	}

	ETexturePatchTessellationMode ToTessellationMode(EPCGTexturePatchTessellationMode InMode)
	{
		switch (InMode)
		{
		case EPCGTexturePatchTessellationMode::Adaptive:     return ETexturePatchTessellationMode::Adaptive;
		case EPCGTexturePatchTessellationMode::AdaptiveFast: return ETexturePatchTessellationMode::AdaptiveFast;
		case EPCGTexturePatchTessellationMode::NonAdaptive:
		default:                                             return ETexturePatchTessellationMode::NonAdaptive;
		}
	}

	ETexturePatchTessellationErrorMode ToTessellationErrorMode(EPCGTexturePatchTessellationErrorMode InMode)
	{
		return InMode == EPCGTexturePatchTessellationErrorMode::Relative ? ETexturePatchTessellationErrorMode::Relative : ETexturePatchTessellationErrorMode::Absolute;
	}

	FTexturePatchChannelConfig ToChannelConfig(const FPCGTexturePatchChannelParams& InParams, UTexture2D* InTexture)
	{
		FTexturePatchChannelConfig Config;
		Config.Texture = InTexture;
		Config.TextureChannelIndex = InParams.TextureChannelIndex;
		Config.AlphaMode = ToAlphaMode(InParams.AlphaMode);
		Config.AlphaChannelIndex = InParams.AlphaChannelIndex;
		Config.SelfMaskTolerance = InParams.SelfMaskTolerance;
		Config.BlendMode = ToBlendMode(InParams.BlendMode);
		Config.FalloffMode = ToFalloffMode(InParams.FalloffMode);
		Config.FalloffDistance = InParams.FalloffDistance;
		Config.CornerRadius = InParams.CornerRadius;
		Config.EncodingScale = InParams.EncodingScale;
		Config.ZeroInEncoding = InParams.ZeroInEncoding;
		return Config;
	}

	/**
	 * Copies the readback images into textures owned by the modifier. Textures the modifier already owns from a previous execution are
	 * reinitialized in place, so that re-executions don't accumulate textures in the modifier.
	 * Returns false if any channel texture could not be set up (that channel is then left out of the modifier).
	 */
	bool InitializeChannelTextures(FPCGTexturePatchInstanceSpawnerContext& InContext, UInstancedTexturePatchModifier& InModifier)
	{
		bool bSuccess = true;
		const TConstArrayView<TObjectPtr<const UPCGTexture2DSingleBaseData>> Sources = InContext.Readback.GetSources();
		const TConstArrayView<PCGTextureHelpers::FReadbackImage> Images = InContext.Readback.GetImages();
		const TConstArrayView<TObjectPtr<UTexturePatchWeightEntry>> PreviousWeightEntries = InModifier.GetWeightChannels();

		InContext.ChannelTextures.SetNum(Sources.Num());

		for (int32 Index = 0; Index < Sources.Num(); ++Index)
		{
			if (!Sources[Index])
			{
				continue;
			}

			if (!Images[Index].IsValid() || Images[Index].Width <= 0 || Images[Index].Height <= 0)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ReadbackFailed", "Failed to read back the texture for {0}."), GetChannelDisplayName(*InContext.Channels[Index])), &InContext);
				bSuccess = false;
				continue;
			}

			// The texture patch needs at least 2x2 pixels to cover the ground between the centers of its outermost pixels.
			if (Images[Index].Width < 2 || Images[Index].Height < 2)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TextureTooSmall", "The texture for {0} is {1}x{2}, texture patches require at least 2x2 pixels."),
					GetChannelDisplayName(*InContext.Channels[Index]), Images[Index].Width, Images[Index].Height), &InContext);
				bSuccess = false;
				continue;
			}

			const UTexturePatchEntry* PreviousEntry = (Index == HeightIndex)
				? static_cast<const UTexturePatchEntry*>(InModifier.GetHeightChannel())
				: (PreviousWeightEntries.IsValidIndex(Index - 1) ? PreviousWeightEntries[Index - 1].Get() : nullptr);

			UTexture2D* Texture = PreviousEntry ? PreviousEntry->GetTextureAsset() : nullptr;

			if (!Texture || Texture->GetOuter() != &InModifier)
			{
				Texture = PCGTextureHelpers::CreateTextureObject(InModifier, Index == HeightIndex ? HeightTextureObjectName : WeightTextureObjectName);
			}

			if (!Texture)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TextureCopyFailed", "Failed to copy the texture for {0} into the modifier."), GetChannelDisplayName(*InContext.Channels[Index])), &InContext);
				bSuccess = false;
				continue;
			}

			PCGTextureHelpers::InitializeTextureFromImage(*Texture, Images[Index]);

			InContext.ChannelTextures[Index] = Texture;
		}

		return bSuccess;
	}
#endif // WITH_EDITOR
}

TArray<FPCGPinProperties> UPCGTexturePatchInstanceSpawnerSettings::InputPinProperties() const
{
	using namespace PCGTexturePatchInstanceSpawnerLocals;

	TArray<FPCGPinProperties> Properties = Super::DefaultPointInputPinProperties();

	Properties.Emplace(ChannelsLabel, FPCGDataTypeInfoTexturePatchChannel::AsId(), /*bInAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("ChannelsTooltip", "Texture patch channels (see Make Texture Patch Channel): at most one height channel, and any number of weight channels. "
			"Weight channels are applied in input order, so channels writing the same weight channel blend over the previous ones. "
			"Their textures are copied into textures owned by the modifier."));

	return Properties;
}

FPCGElementPtr UPCGTexturePatchInstanceSpawnerSettings::CreateElement() const
{
	return MakeShared<FPCGTexturePatchInstanceSpawnerElement>();
}

void FPCGTexturePatchInstanceSpawnerContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(Channels);
	Readback.AddReferencedObjects(Collector);
	Collector.AddReferencedObjects(ChannelTextures);
}

bool FPCGTexturePatchInstanceSpawnerElement::ExecuteInternal(FPCGContext* InContext) const
{
#if !WITH_EDITOR
	UE_LOGF(LogPCGMegaMeshInterop, Error, "PCG Texture Patch Spawning is not supported at runtime.");
	return true;
#else
	using namespace PCGTexturePatchInstanceSpawnerLocals;

	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTexturePatchInstanceSpawnerElement::ExecuteInternal);

	FPCGTexturePatchInstanceSpawnerContext* Context = static_cast<FPCGTexturePatchInstanceSpawnerContext*>(InContext);
	check(Context);

	const UPCGTexturePatchInstanceSpawnerSettings* Settings = Context->GetInputSettings<UPCGTexturePatchInstanceSpawnerSettings>();
	check(Settings);

	if (!Context->bInitialized)
	{
		Context->bInitialized = true;

		// Points are forwarded as is.
		for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
			Output.Pin = PCGPinConstants::DefaultOutputLabel;
		}

		IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
		if (!ExecutionSource)
		{
			return true;
		}

		AMeshPartition* MegaMesh = Settings->AffectedMegaMesh.Get();
		if (!MegaMesh)
		{
			// Only fall back to the closest mesh partition when none is set, not when the set one isn't loaded.
			if (!Settings->AffectedMegaMesh.IsNull())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AffectedMegaMeshNotLoaded", "The affected MeshPartition '{0}' is not loaded."),
					FText::FromString(Settings->AffectedMegaMesh.ToString())), Context);
				return true;
			}

			MegaMesh = Utils::FindClosestMegaMesh(*ExecutionSource);
		}

		if (!MegaMesh)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoAffectedMegaMesh", "Could not find a MeshPartition to target."), Context);
			return true;
		}

		Utils::FGetPCGManagedMegaMeshModifierParams ResourceParams;
		ResourceParams.PCGContext = Context;
		ResourceParams.Element = this;
		ResourceParams.MegaMesh = MegaMesh;
		ResourceParams.Layer = Settings->Type;
		ResourceParams.Priority = Settings->Priority;

		bool bModifierWasReset = false;
		UInstancedTexturePatchModifier* Modifier = Utils::GetPCGManagedMegaMeshModifier<UInstancedTexturePatchModifier>(ResourceParams, bModifierWasReset);
		if (!Modifier)
		{
			return true;
		}

		if (!bModifierWasReset)
		{
			// Inputs and settings are unchanged: the modifier keeps its instances and textures.
			return true;
		}

		Context->Modifier = Modifier;
		Context->InitialComponentLocation = Modifier->GetComponentLocation();

		GatherChannels(Context, Context->Channels);

		TArray<TObjectPtr<const UPCGTexture2DSingleBaseData>> Textures;
		Textures.Reserve(Context->Channels.Num());

		for (const UPCGTexturePatchChannelData* Channel : Context->Channels)
		{
			Textures.Add(Channel ? Channel->GetTextureData() : nullptr);
		}

		Context->Readback.Init(MoveTemp(Textures));
	}

	UInstancedTexturePatchModifier* Modifier = Context->Modifier.Get();
	if (!Modifier)
	{
		return true;
	}

	// Wait for the readback of the channel textures.
	if (!Context->Readback.Poll(Context))
	{
		Context->PauseUntilNextFrame();
		return false;
	}

	if (!Context->bTexturesInitialized)
	{
		Context->bTexturesInitialized = true;

		// On failure the modifier is set up without the failed channels, and is not committed so that the next execution retries.
		Context->bChannelTexturesFailed = !InitializeChannelTextures(*Context, *Modifier);
	}

	// The modifier reads the texture source when configured, wait for the textures to be fully built first.
	for (const TObjectPtr<UTexture2D>& Texture : Context->ChannelTextures)
	{
		if (Texture && !PCGTextureHelpers::IsTextureReady(*Texture))
		{
			Context->PauseUntilNextFrame();
			return false;
		}
	}

	FInstancedTexturePatchConfig Config;
	Config.UnscaledPatchCoverage = Settings->UnscaledPatchCoverage;
	Config.VerticalPatchExtentUp = Settings->VerticalPatchExtentUp;
	Config.VerticalPatchExtentDown = Settings->VerticalPatchExtentDown;
	Config.TessellationMode = ToTessellationMode(Settings->TessellationMode);
	Config.TessellationErrorMode = ToTessellationErrorMode(Settings->TessellationErrorMode);
	Config.TessellationError = Settings->TessellationError;
	Config.MinimumEdgeLength = Settings->MinimumEdgeLength;
	Config.MaximumEdgeLength = Settings->MaximumEdgeLength;
	Config.TessellationFeatureSensitivity = Settings->TessellationFeatureSensitivity;
	Config.bTessellationMeshRegularization = Settings->bTessellationMeshRegularization;
	Config.DetailAdjustmentChannelName = Settings->DetailAdjustmentChannelName;
	const UPCGTexturePatchChannelData* HeightChannel = Context->Channels[HeightIndex];
	Config.HeightChannel = ToChannelConfig(HeightChannel ? HeightChannel->GetParams() : PCGTexturePatchChannel::MakeDefaultParams(EPCGTexturePatchChannelType::Height), Context->ChannelTextures[HeightIndex]);

	Config.WeightChannels.Reserve(Context->Channels.Num() - 1);
	for (int32 Index = HeightIndex + 1; Index < Context->Channels.Num(); ++Index)
	{
		const UPCGTexturePatchChannelData& Channel = *Context->Channels[Index];
		FTexturePatchChannelConfig& WeightConfig = Config.WeightChannels.Add_GetRef(ToChannelConfig(Channel.GetParams(), Context->ChannelTextures[Index]));
		WeightConfig.WeightChannelName = Channel.GetWeightChannelName();
		WeightConfig.bApplyHeightMinMaxBlend = Channel.GetApplyHeightMinMaxBlend();
		WeightConfig.HeightMinMaxBlendDistance = Channel.GetHeightMinMaxBlendDistance();
	}

	Modifier->Configure(Config);

	// One patch instance per point, as a world space offset from the component location (see UInstancedTexturePatchModifier::AddInstances).
	const FVector ComponentLocation = Modifier->GetComponentLocation();
	TArray<FVector> InstanceLocations;

	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Input.Data);
		if (!PointData)
		{
			PCGLog::InputOutput::LogTypedDataNotFoundWarning(EPCGDataType::Point, PCGPinConstants::DefaultInputLabel, Context);
			continue;
		}

		const TConstPCGValueRange<FTransform> TransformRange = PointData->GetConstTransformValueRange();
		InstanceLocations.Reserve(InstanceLocations.Num() + TransformRange.Num());

		for (const FTransform& PointTransform : TransformRange)
		{
			InstanceLocations.Add(PointTransform.GetLocation() - ComponentLocation);
		}
	}

	Modifier->AddInstances(InstanceLocations);

	// Only commit a fully built modifier for reuse. If the component moved during the readback, the offsets don't match the location
	// in the inputs CRC, so don't commit.
	if (!Context->bChannelTexturesFailed && ComponentLocation.Equals(Context->InitialComponentLocation))
	{
		Utils::CommitPCGManagedMegaMeshModifier(*Context, *Modifier);
	}

	return true;
#endif // WITH_EDITOR
}

void FPCGTexturePatchInstanceSpawnerElement::GetDependenciesCrc(const FPCGGetDependenciesCrcParams& InParams, FPCGCrc& OutCrc) const
{
	FPCGCrc Crc;
	FPCGMegaMeshModifierSpawnerElementBase::GetDependenciesCrc(InParams, Crc);

#if WITH_EDITOR
	// Instance locations are offsets from the modifier component, which is attached to the execution actor: moving the actor must rebuild the
	// instances even when the input points are unchanged. Rotation and scale are applied by the component transform when building.
	if (InParams.ExecutionSource)
	{
		FVector Location = InParams.ExecutionSource->GetExecutionState().GetTransform().GetLocation();
		FArchiveCrc32 Ar;
		Ar << Location;
		Crc.Combine(Ar.GetCrc());
	}
#endif // WITH_EDITOR

	OutCrc = Crc;
}
}

#undef LOCTEXT_NAMESPACE
