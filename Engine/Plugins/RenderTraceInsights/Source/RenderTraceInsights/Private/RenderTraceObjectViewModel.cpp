// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderTraceObjectViewModel.h"

namespace UE
{
namespace RenderTraceInsights
{

FRenderTraceLink FRenderTraceLink::ToObject(ERenderTraceObjectKind InKind, uint32 InID)
{
	FRenderTraceLink Link;
	Link.Kind = InKind;
	Link.ID = InID;
	return Link;
}

FRenderTraceLink FRenderTraceLink::ToEvent(uint32 InEventID)
{
	FRenderTraceLink Link;
	Link.ID = InEventID;
	Link.bIsEvent = true;
	return Link;
}

FRenderTraceLink FRenderTraceLink::ToTime(double InTime)
{
	FRenderTraceLink Link;
	Link.Time = InTime;
	Link.bIsTime = true;
	return Link;
}

void AddField(TArray<FRenderTraceField>& Fields, const FString& Label, const FString& Value, const FRenderTraceLink& Link)
{
	FRenderTraceField& Field = Fields.AddDefaulted_GetRef();
	Field.Label = Label;
	Field.Value = Value;
	Field.Link = Link;
}

void AddField(FRenderTraceSection& Section, const FString& Label, const FString& Value, const FRenderTraceLink& Link)
{
	AddField(Section.Fields, Label, Value, Link);
}

namespace RenderTraceFormat
{

FString Address(uint64 InAddress)
{
	return FString::Printf(TEXT("%016llX"), InAddress);
}

FString Time(double InTime)
{
	return FString::Printf(TEXT("%.6f s"), InTime);
}

FString Duration(double InSeconds)
{
	return FString::Printf(TEXT("%.6f s"), InSeconds);
}

FString FeatureLevel(uint8 InFeatureLevel)
{
	// Matches ERHIFeatureLevel::Type.
	switch (InFeatureLevel)
	{
	case 1:
		return TEXT("ES3_1");
	case 3:
		return TEXT("SM5");
	case 4:
		return TEXT("SM6");
	default:
		return FString::Printf(TEXT("%u"), InFeatureLevel);
	}
}

FString MeshPass(uint8 InMeshPass)
{
	// Matches ENaniteMeshPass::Type.
	switch (InMeshPass)
	{
	case 0:
		return TEXT("BasePass");
	case 1:
		return TEXT("LumenCardCapture");
	case 2:
		return TEXT("MaterialCache");
	default:
		return FString::Printf(TEXT("%u"), InMeshPass);
	}
}

FString PipelineKind(ENaniteShadingPipelineKind Kind)
{
	switch (Kind)
	{
	case ENaniteShadingPipelineKind::Triangle:
		return TEXT("Triangle");
	case ENaniteShadingPipelineKind::Voxel:
		return TEXT("Voxel");
	case ENaniteShadingPipelineKind::Curve:
		return TEXT("Curve");
	default:
		return FString::Printf(TEXT("%u"), static_cast<uint8>(Kind));
	}
}

FString BufferRole(bool bIsVS)
{
	return bIsVS ? TEXT("VS") : TEXT("Main");
}

FString FeatureLevelMask(uint8 Mask)
{
	TArray<FString> Names;
	for (uint8 Level = 0; Level < 8; ++Level)
	{
		if (Mask & (1u << Level))
		{
			Names.Add(FeatureLevel(Level));
		}
	}
	return Names.IsEmpty() ? FString(TEXT("none")) : FString::Join(Names, TEXT(", "));
}

FString MaterialUpdateSource(EMaterialUpdateSource Source)
{
	switch (Source)
	{
	case EMaterialUpdateSource::ShaderCompile:
		return TEXT("Shader compilation");
	case EMaterialUpdateSource::UpdateContext:
		return TEXT("Update context");
	default:
		return FString::Printf(TEXT("%u"), static_cast<uint8>(Source));
	}
}

FString MaterialUpdateRefreshMode(EMaterialUpdateRefreshMode RefreshMode)
{
	switch (RefreshMode)
	{
	case EMaterialUpdateRefreshMode::None:
		return TEXT("None");
	case EMaterialUpdateRefreshMode::StaticDrawLists:
		return TEXT("StaticDrawLists");
	case EMaterialUpdateRefreshMode::RecreateRenderStates:
		return TEXT("RecreateRenderStates");
	case EMaterialUpdateRefreshMode::ReregisterComponents:
		return TEXT("ReregisterComponents");
	default:
		return FString::Printf(TEXT("%u"), static_cast<uint8>(RefreshMode));
	}
}

FString MaterialUpdateOptions(uint32 Options)
{
	// Must match FMaterialUpdateContext::EOptions.
	static const TPair<uint32, const TCHAR*> Flags[] =
	{
		{ 0x01, TEXT("ReregisterComponents") },
		{ 0x02, TEXT("SyncWithRenderingThread") },
		{ 0x04, TEXT("RecreateRenderStates") },
		{ 0x08, TEXT("SkipRecacheStaticPermutations") },
		{ 0x10, TEXT("SkipUpdateStaticDrawLists") },
	};

	TArray<FString> Names;
	uint32 UnknownFlags = Options;
	for (const TPair<uint32, const TCHAR*>& Flag : Flags)
	{
		if (Options & Flag.Key)
		{
			Names.Add(Flag.Value);
			UnknownFlags &= ~Flag.Key;
		}
	}
	if (UnknownFlags != 0)
	{
		Names.Add(FString::Printf(TEXT("0x%X"), UnknownFlags));
	}
	return Names.IsEmpty() ? FString(TEXT("none")) : FString::Join(Names, TEXT(" | "));
}

FString MaterialUpdateKind(const FMaterialUpdateRecord& Update)
{
	if (!Update.bBeginObserved)
	{
		return TEXT("unknown (began before the trace)");
	}
	if (Update.Source != EMaterialUpdateSource::UpdateContext)
	{
		return MaterialUpdateSource(Update.Source);
	}
	return Update.bEndObserved
		? FString::Printf(TEXT("%s, %s"), *MaterialUpdateSource(Update.Source), *MaterialUpdateRefreshMode(Update.RefreshMode))
		: FString::Printf(TEXT("%s, not ended"), *MaterialUpdateSource(Update.Source));
}

FString CapturedSerial(int32 CapturedSerialNumber, int32 ProxySerialNumber)
{
	if (ProxySerialNumber == INDEX_NONE)
	{
		return FString::Printf(TEXT("%d / ?"), CapturedSerialNumber);
	}

	return FString::Printf(TEXT("%d / %d"), CapturedSerialNumber, ProxySerialNumber);
}

FString SerialWithGap(int32 SerialNumber, int32 PreviousSerialNumber)
{
	if (PreviousSerialNumber != INDEX_NONE && SerialNumber - PreviousSerialNumber > 1)
	{
		return FString::Printf(TEXT("%d (+%d)"), SerialNumber, SerialNumber - PreviousSerialNumber);
	}

	return FString::Printf(TEXT("%d"), SerialNumber);
}

FString UniformBuffer(const IRenderTraceProvider& Provider, uint32 ID)
{
	if (ID == INVALID_EVENT_ID)
	{
		return TEXT("none");
	}

	const FUniformBufferInstance& Buffer = Provider.GetUniformBuffer(ID);
	return FString::Printf(TEXT("%s (ID %u)"), *Address(Buffer.Address), ID);
}

FString MaterialProxy(const IRenderTraceProvider& Provider, uint32 ID)
{
	if (ID == INVALID_EVENT_ID)
	{
		return TEXT("none");
	}

	const FMaterialProxyInstance& Proxy = Provider.GetMaterialProxy(ID);
	return FString::Printf(TEXT("%s (%s, ID %u)"), Proxy.Name ? Proxy.Name : TEXT("unknown"), *Address(Proxy.Address), ID);
}

FString Primitive(const IRenderTraceProvider& Provider, uint32 ID)
{
	if (ID == INVALID_EVENT_ID)
	{
		return TEXT("none");
	}

	const FPrimitiveSceneInfoRecord& Record = Provider.GetPrimitiveSceneInfo(ID);
	return FString::Printf(TEXT("%s, PrimitiveId %u (%s)"), Record.OwnerName ? Record.OwnerName : TEXT("unknown"), Record.PrimitiveComponentId, *Address(Record.Address));
}

FString CreateTime(double InTime, bool bObserved)
{
	return bObserved ? Time(InTime) : TEXT("before trace start");
}

FString DestroyTime(double InTime, bool bDestroyed, bool bObserved)
{
	if (!bDestroyed)
	{
		return TEXT("alive");
	}

	return bObserved ? Time(InTime) : FString::Printf(TEXT("%s (inferred, address reused)"), *Time(InTime));
}

FString Lifetime(double InCreateTime, double InDestroyTime, bool bDestroyed, bool bCreateObserved, bool bDestroyObserved)
{
	if (!bDestroyed)
	{
		return TEXT("");
	}

	// An unobserved creation time is the first sighting, so it can only be later than the real creation. An unobserved destruction time
	// was inferred from the reuse of the address, so it can only be later than the real destruction. With both unobserved, neither
	// direction is bounded.
	const FString DurationText = Duration(InDestroyTime - InCreateTime);
	if (bCreateObserved)
	{
		return bDestroyObserved ? DurationText : FString::Printf(TEXT("<= %s"), *DurationText);
	}
	return bDestroyObserved ? FString::Printf(TEXT(">= %s"), *DurationText) : FString(TEXT("unknown"));
}

} //namespace RenderTraceFormat

} //namespace RenderTraceInsights
} //namespace UE
