// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Rendering/MorphTargetBuild.h"

#include "Rendering/MorphTargetData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"

#if WITH_EDITOR
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/CachedConfigReads.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "PlatformInfo.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Templates/SharedPointer.h"
#endif

extern int32 GSkinCacheRecomputeTangents;

namespace UE::MorphTargetBuild
{

bool NeedsTangents(bool bRecomputeTangents, ESkinVertexColorChannel VertexMaskChannel)
{
	if (GSkinCacheRecomputeTangents > 0 && (bRecomputeTangents || GSkinCacheRecomputeTangents == 1))
	{
		return VertexMaskChannel != ESkinVertexColorChannel::None;
	}
	return true;
}

TArray<FMorphTargetVertexRange, TInlineAllocator<16>> GetVertexRanges(TConstArrayView<FSkelMeshRenderSection> RenderSections)
{
	TArray<FMorphTargetVertexRange, TInlineAllocator<16>> Ranges;
	Ranges.Reserve(RenderSections.Num());
	for (const FSkelMeshRenderSection& RenderSection : RenderSections)
	{
		FMorphTargetVertexRange& Range = Ranges.AddDefaulted_GetRef();
		Range.FirstVertex = RenderSection.BaseVertexIndex;
		Range.NumVertices = RenderSection.NumVertices;
		Range.bNeedsTangents = NeedsTangents(RenderSection.bRecomputeTangent, RenderSection.RecomputeTangentsVertexMaskChannel);
		Range.bCanSkipTangentsOnGPU = RenderSection.bRecomputeTangent && RenderSection.RecomputeTangentsVertexMaskChannel == ESkinVertexColorChannel::None;
	}
	return Ranges;
}

#if WITH_EDITOR
void PopulateDeltas(
	FMorphTargetLODModel& OutModel,
	TConstArrayView<FMorphTargetDelta> Deltas,
	TConstArrayView<FSkelMeshSection> Sections,
	bool bCompareNormal,
	bool bGeneratedByReductionSetting,
	float InPositionThreshold)
{
	const FMorphTargetDelta* ExistingBegin = OutModel.Vertices.GetData();
	const FMorphTargetDelta* ExistingEnd = ExistingBegin + OutModel.Vertices.Num();
	const FMorphTargetDelta* InputBegin = Deltas.GetData();
	const FMorphTargetDelta* InputEnd = InputBegin + Deltas.Num();
	const bool bAliasesExistingVertices =
		Deltas.Num() > 0 &&
		OutModel.Vertices.Num() > 0 &&
		InputBegin < ExistingEnd &&
		ExistingBegin < InputEnd;

	TArray<FMorphTargetDelta> AliasedDeltasCopy;
	if (bAliasesExistingVertices)
	{
		AliasedDeltasCopy.Append(Deltas.GetData(), Deltas.Num());
		Deltas = AliasedDeltasCopy;
	}
	else
	{
		OutModel.NumBaseMeshVerts = Deltas.Num();
	}

	OutModel.Vertices.Reset(Deltas.Num());
	OutModel.SectionIndices.Reset();
	OutModel.bGeneratedByEngine = bGeneratedByReductionSetting;

	const float PositionThresholdSquared = FMath::Square(InPositionThreshold);
	for (const FMorphTargetDelta& Delta : Deltas)
	{
		if (Delta.PositionDelta.SizeSquared() > PositionThresholdSquared ||
			(bCompareNormal && Delta.TangentZDelta.SizeSquared() > 0.01f))
		{
			OutModel.Vertices.Add(Delta);
			for (int32 SectionIdx = 0; SectionIdx < Sections.Num(); ++SectionIdx)
			{
				if (OutModel.SectionIndices.Contains(SectionIdx))
				{
					continue;
				}
				const uint32 BaseVertexBufferIndex = static_cast<uint32>(Sections[SectionIdx].GetVertexBufferIndex());
				const uint32 LastVertexBufferIndex = BaseVertexBufferIndex + Sections[SectionIdx].GetNumVertices();
				if (BaseVertexBufferIndex <= Delta.SourceIdx && Delta.SourceIdx < LastVertexBufferIndex)
				{
					OutModel.SectionIndices.AddUnique(SectionIdx);
					break;
				}
			}
		}
	}

	// Sequential base-mesh vertex order is required by CPU blend iterators and codec batch encoding.
	OutModel.Vertices.Sort(
		[](const FMorphTargetDelta& A, const FMorphTargetDelta& B)
		{
			return A.SourceIdx < B.SourceIdx;
		});

	OutModel.Vertices.Shrink();
	OutModel.NumVertices = OutModel.Vertices.Num();
}

namespace
{
	struct FCachedCookTargetMorphTangentConfig
	{
		bool bRequiresCPUMorphTangents = false;
#if UE_WITH_CONFIG_TRACKING
		TSharedPtr<const UE::ConfigAccessTracking::FRecordedConfigReads> ConfigReads;
#endif
	};

	FCriticalSection GCookTargetMorphTangentCriticalSection;
	TMap<FName, FCachedCookTargetMorphTangentConfig> GCachedCookTargetMorphTangentConfigs;

	bool ComputeCookTargetCPUOnlyMorphCVarConfigured(const FName IniPlatformName)
	{
#if ALLOW_OTHER_PLATFORM_CONFIG
		FConfigCacheIni* PlatformConfig = FConfigCacheIni::ForPlatform(IniPlatformName);
#else
		FConfigCacheIni* PlatformConfig = GConfig;
#endif
		if (PlatformConfig)
		{
			int32 MorphTargetMode = 1;
			if ((PlatformConfig->GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.MorphTarget.Mode"), MorphTargetMode, GEngineIni) && MorphTargetMode == 0)
				|| (PlatformConfig->GetInt(TEXT("SystemSettings"), TEXT("r.MorphTarget.Mode"), MorphTargetMode, GEngineIni) && MorphTargetMode == 0)
				|| (PlatformConfig->GetInt(TEXT("ConsoleVariables"), TEXT("r.MorphTarget.Mode"), MorphTargetMode, GEngineIni) && MorphTargetMode == 0))
			{
				return true;
			}

			bool bUseGPUMorphTargets = true;
			if (PlatformConfig->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("bUseGPUMorphTargets"), bUseGPUMorphTargets, GEngineIni) && !bUseGPUMorphTargets)
			{
				return true;
			}
		}

		const FString PlatformNameStr = IniPlatformName.ToString();
		const FName MorphModeCVarName("r.MorphTarget.Mode");
		for (UDeviceProfile* DeviceProfile : UDeviceProfileManager::Get().Profiles)
		{
			if (!DeviceProfile || DeviceProfile->DeviceType != PlatformNameStr)
			{
				continue;
			}

			const TMap<FName, TSet<FString>> ReferencedCVars = UDeviceProfileManager::GetAllReferencedDeviceProfileCVars(DeviceProfile);
			if (const TSet<FString>* ModeValues = ReferencedCVars.Find(MorphModeCVarName))
			{
				for (const FString& ModeValue : *ModeValues)
				{
					if (FCString::Atoi(*ModeValue) == 0)
					{
						return true;
					}
				}
			}
		}

		return false;
	}
}

bool DoesCookTargetRequireCPUMorphTangents(const ITargetPlatform& Platform)
{
	if (Platform.SupportsFeature(ETargetPlatformFeatures::MobileRendering))
	{
		return true;
	}

	const FName IniPlatformName = Platform.GetPlatformInfo().IniPlatformName;
	if (IniPlatformName.IsNone())
	{
		return false;
	}

#if UE_WITH_CONFIG_TRACKING
	const bool bProvideConfigReads = UE::ConfigAccessTracking::ShouldProvideCachedConfigReads(
		WriteToString<128>(TEXTVIEW("MorphTargetRequireCPUTangents:"), IniPlatformName));
	TSharedPtr<const UE::ConfigAccessTracking::FRecordedConfigReads> CachedConfigReads;
#endif
	bool bFoundCached = false;
	bool bCachedResult = false;
	{
		FScopeLock ScopeLock(&GCookTargetMorphTangentCriticalSection);
		if (const FCachedCookTargetMorphTangentConfig* Cached = GCachedCookTargetMorphTangentConfigs.Find(IniPlatformName))
		{
			bFoundCached = true;
			bCachedResult = Cached->bRequiresCPUMorphTangents;
#if UE_WITH_CONFIG_TRACKING
			if (!bProvideConfigReads)
			{
				return bCachedResult;
			}
			CachedConfigReads = Cached->ConfigReads;
#else
			return bCachedResult;
#endif
		}
	}

#if UE_WITH_CONFIG_TRACKING
	if (bFoundCached && CachedConfigReads)
	{
		CachedConfigReads->Replay();
		return bCachedResult;
	}

	TSharedPtr<UE::ConfigAccessTracking::FRecordedConfigReads> RecordedConfigReads;
	TOptional<UE::ConfigAccessTracking::FConfigReadRecorder> ConfigReadRecorder;
	if (UE::ConfigAccessTracking::IsConfigReadTrackingActive())
	{
		RecordedConfigReads = MakeShared<UE::ConfigAccessTracking::FRecordedConfigReads>();
		ConfigReadRecorder.Emplace(*RecordedConfigReads);
	}
#endif

	const bool bRequiresCPUMorphTangents = ComputeCookTargetCPUOnlyMorphCVarConfigured(IniPlatformName);

#if UE_WITH_CONFIG_TRACKING
	ConfigReadRecorder.Reset();
#endif

	{
		FScopeLock ScopeLock(&GCookTargetMorphTangentCriticalSection);
		FCachedCookTargetMorphTangentConfig& Cached = GCachedCookTargetMorphTangentConfigs.FindOrAdd(IniPlatformName);
		Cached.bRequiresCPUMorphTangents = bRequiresCPUMorphTangents;
#if UE_WITH_CONFIG_TRACKING
		if (RecordedConfigReads)
		{
			Cached.ConfigReads = MoveTemp(RecordedConfigReads);
		}
#endif
	}

	return bRequiresCPUMorphTangents;
}

EShaderPlatform GetCookTargetMorphShaderPlatform(const ITargetPlatform& Platform)
{
	TArray<FName> ShaderFormats;
	Platform.GetAllTargetedShaderFormats(ShaderFormats);
	for (const FName ShaderFormat : ShaderFormats)
	{
		const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(ShaderFormat);
		if (FMorphTargetVertexInfoBuffers::IsPlatformShaderSupported(ShaderPlatform))
		{
			return ShaderPlatform;
		}
	}

	if (!ShaderFormats.IsEmpty())
	{
		return ShaderFormatToLegacyShaderPlatform(ShaderFormats[0]);
	}

	return GMaxRHIShaderPlatform;
}
#endif // WITH_EDITOR

}
