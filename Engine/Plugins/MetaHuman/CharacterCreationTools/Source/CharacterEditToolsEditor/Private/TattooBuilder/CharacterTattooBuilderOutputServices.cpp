// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderEditorServices.h"

#include "Engine/Texture.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureDefines.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Async/ParallelFor.h"
#include "TattooBuilder/CharacterTattooBuilderOutputPasses.h"
#include "Containers/Ticker.h"
#include "Memory/SharedBuffer.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "HAL/PlatformTime.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderOutputServices"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderOutputs, Log, All);

/**
 * Assembly outputs: the offline render targets become real textures, and the assembled material instance
 * constants get the same parameter set the live MID binding writes (CharacterTattooBuilderMaterialBinding.cpp).
 */
namespace UE::CharacterEditToolsEditor::Tattoo::OutputPrivate
{
	bool HasTextureParameter(TNotNull<const UMaterialInstanceConstant*> InMaterial, FName InName)
	{
		UTexture* Value = nullptr;
		const UMaterial* ParentMaterial = InMaterial->GetMaterial();
		return !InName.IsNone() && ParentMaterial && ParentMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(InName), Value);
	}

	bool HasScalarParameter(TNotNull<const UMaterialInstanceConstant*> InMaterial, FName InName)
	{
		float Value = 0.f;
		const UMaterial* ParentMaterial = InMaterial->GetMaterial();
		return !InName.IsNone() && ParentMaterial && ParentMaterial->GetScalarParameterValue(FHashedMaterialParameterInfo(InName), Value);
	}

	/** Writes InValue when the material has the parameter; otherwise records it as missing. Null values are skipped (as the MID binding). */
	void SetTexture(TNotNull<UMaterialInstanceConstant*> InMaterial, FName InName, UTexture* InValue, TArray<FName>& OutMissing)
	{
		if (InName.IsNone())
		{
			return;
		}
		if (!HasTextureParameter(InMaterial, InName))
		{
			OutMissing.Add(InName);
			return;
		}
		if (InValue)
		{
			InMaterial->GetPartial<FMaterialInstanceConstantBuildData>().SetTextureParameterValueEditorOnly(FMaterialParameterInfo(InName), InValue);
		}
	}

	void SetScalars(TNotNull<UMaterialInstanceConstant*> InMaterial, const TMap<FName, float>& InScalars, TArray<FName>& OutMissing)
	{
		for (const TPair<FName, float>& Scalar : InScalars)
		{
			if (!HasScalarParameter(InMaterial, Scalar.Key))
			{
				OutMissing.Add(Scalar.Key);
				continue;
			}
			InMaterial->GetPartial<FMaterialInstanceConstantBuildData>().SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Scalar.Key), Scalar.Value);
		}
	}

	/** The texture MakeOutputTexture creates. */
	struct FOutputTextureDesc
	{
		/** Outer of the texture; null = the transient package. */
		UObject* Outer = nullptr;

		/** Name of the texture; made unique when the outer already has one. */
		FName Name;

		/** Width of the mip, in texels. */
		int32 Width = 0;

		/** Height of the mip, in texels. */
		int32 Height = 0;

		/** True: BGRA8 sRGB colour; false: G8 linear alpha. */
		bool bSRGB = true;

		/** The colour texture is BC7 instead of BC3. */
		bool bHighQualityCompression = false;
	};

	/**
	 * A new Assembly texture from one 8-bit mip (BGRA8 when InDesc.bSRGB, else G8). Colour: BC3 (TC_Default with alpha) or BC7 on
	 * request, chosen here so the 4K texture compiles once; mips come from the texture group.
	 */
	UTexture2D* MakeOutputTexture(const FOutputTextureDesc& InDesc, TArray64<uint8>&& InData)
	{
		const int32 Width = InDesc.Width;
		const int32 Height = InDesc.Height;
		const bool bSRGB = InDesc.bSRGB;
		check(InData.Num() == int64(Width) * Height * (bSRGB ? 4 : 1));
		UObject* const Outer = InDesc.Outer ? InDesc.Outer : GetTransientPackage();
		// A second run into the same outer (the transient package) never replaces a texture an earlier build still references;
		// the name keeps its plain part, which the pipeline uses as the unpacked asset name.
		FName Name = InDesc.Name;
		if (StaticFindObjectFast(nullptr, Outer, Name))
		{
			Name = MakeUniqueObjectName(Outer, UTexture2D::StaticClass(), InDesc.Name);
		}
		UTexture2D* Texture = NewObject<UTexture2D>(Outer, Name, RF_Public);
		// The source takes the bytes over (no copy of the 64 MiB at 4K).
		Texture->GetPartial<FTextureBuildData>().Source.Init(Width, Height, /*NumSlices*/ 1, /*NumMips*/ 1, bSRGB ? TSF_BGRA8 : TSF_G8,
			UE::Serialization::FEditorBulkData::FSharedBufferWithID(MakeSharedBufferFromArray(MoveTemp(InData))));
		Texture->SRGB = bSRGB;
		Texture->CompressionSettings = bSRGB ? (InDesc.bHighQualityCompression ? TC_BC7 : TC_Default) : TC_Grayscale;
		Texture->GetPartial<FTextureBuildData>().CompressionNoAlpha = false;
		Texture->LODGroup = TEXTUREGROUP_Character;
		Texture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_FromTextureGroup;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->PostEditChange();
		return Texture;
	}

	/** Linear colour map pixels -> BGRA8 sRGB (A linear), as the GPU encode (rounded to nearest). */
	void EncodeBGRA8(const TArray<FLinearColor>& InPixels, int32 InWidth, int32 InHeight, TArray64<uint8>& OutBGRA)
	{
		OutBGRA.SetNumUninitialized(int64(InWidth) * InHeight * 4);
		ParallelFor(InHeight, [&InPixels, &OutBGRA, InWidth](int32 InRow)
		{
			for (int32 Index = InRow * InWidth; Index < (InRow + 1) * InWidth; ++Index)
			{
				const FLinearColor& Linear = InPixels[Index];
				auto SRGB = [](float InValue)
				{
					const float L = FMath::Clamp(InValue, 0.f, 1.f);
					const float S = L <= 0.0031308f ? L * 12.92f : 1.055f * FMath::Pow(L, 1.f / 2.4f) - 0.055f;
					return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(S, 0.f, 1.f) * 255.f));
				};
				uint8* Out = OutBGRA.GetData() + int64(Index) * 4;
				Out[0] = SRGB(Linear.B);
				Out[1] = SRGB(Linear.G);
				Out[2] = SRGB(Linear.R);
				Out[3] = static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Linear.A, 0.f, 1.f) * 255.f));
			}
		});
	}

	/**
	 * The save's staging readback, render thread only. Creating a 64 MiB staging buffer costs 5-20 ms, so one is kept for the next
	 * surface of the same Assembly and released after ReadbackIdleSeconds without a save (and before the engine exits).
	 */
	struct FReadbackCache
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		FIntPoint Extent = FIntPoint::ZeroValue;
	};
	constexpr double ReadbackIdleSeconds = 2.0;

	FReadbackCache& GetReadbackCache()
	{
		static FReadbackCache Cache;
		return Cache;
	}

	void ReleaseReadbackCache()
	{
		ENQUEUE_RENDER_COMMAND(TattooSaveReleaseReadback)([](FRHICommandListImmediate&)
		{
			GetReadbackCache().Readback.Reset();
			GetReadbackCache().Extent = FIntPoint::ZeroValue;
		});
	}

	/** Game thread, after a save: (re)arms the idle release. */
	void ScheduleReadbackRelease()
	{
		static double LastUseSeconds = 0.0;
		static FTSTicker::FDelegateHandle Ticker;
		static bool bExitHooked = false;
		LastUseSeconds = FPlatformTime::Seconds();
		if (!bExitHooked)
		{
			bExitHooked = true;
			FCoreDelegates::OnEnginePreExit.AddLambda([]()
			{
				if (Ticker.IsValid())
				{
					FTSTicker::RemoveTicker(Ticker);
					Ticker.Reset();
				}
				ReleaseReadbackCache();
				FlushRenderingCommands();
			});
		}
		if (!Ticker.IsValid())
		{
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				if (FPlatformTime::Seconds() - LastUseSeconds < ReadbackIdleSeconds)
				{
					return true;
				}
				ReleaseReadbackCache();
				Ticker.Reset();
				return false;
			}), 0.5f);
		}
	}

	/** Where ReadColorAsBGRA8 spent its time (the save's log). */
	struct FReadbackTimings
	{
		/** GPU dilate + encode + copy, until the GPU is idle. */
		double GpuMs = 0.0;

		/** Copy of the readback into the output bytes. */
		double CopyMs = 0.0;
	};

	/**
	 * InColor (the colour map: rgb = linear colour, a = coverage; any output format) -> on the GPU: colour dilation (InDilateRings)
	 * and encode to sRGB BGRA8 bytes -> one readback of 4 B/texel into OutBGRA (W * H * 4). Blocks until the bytes are copied.
	 */
	bool ReadColorAsBGRA8(UTextureRenderTarget2D* InColor, int32 InDilateRings, TArray64<uint8>& OutBGRA, FReadbackTimings& OutTimings)
	{
		OutTimings = FReadbackTimings();
		FTextureRenderTargetResource* Resource = InColor->GameThread_GetRenderTargetResource();
		const int32 Width = static_cast<int32>(InColor->SizeX);
		const int32 Height = static_cast<int32>(InColor->SizeY);
		if (!Resource || Width <= 0 || Height <= 0)
		{
			return false;
		}
		OutBGRA.SetNumUninitialized(int64(Width) * Height * 4);
		bool bRead = false;
		ENQUEUE_RENDER_COMMAND(TattooSaveEncode)([Resource, InDilateRings, Width, Height, &OutBGRA, &bRead, &OutTimings](FRHICommandListImmediate& RHICmdList)
		{
			const double GpuStart = FPlatformTime::Seconds();
			using namespace UE::CharacterEditTools::Shaders;
			FRHITexture* Texture = Resource->GetRenderTargetTexture();
			if (!Texture || Texture->GetDesc().Extent != FIntPoint(Width, Height))
			{
				return;
			}
			FReadbackCache& Cache = GetReadbackCache();
			if (!Cache.Readback || Cache.Extent != FIntPoint(Width, Height))
			{
				Cache.Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("TattooBuilder.SaveReadback"));
				Cache.Extent = FIntPoint(Width, Height);
			}
			FRHIGPUTextureReadback& Readback = *Cache.Readback;
			{
				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TattooSaveEncode %dx%d", Width, Height));
				const FRDGTextureRef Source = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Texture, TEXT("TattooBuilder.SaveSource")));
				const FRDGTextureRef Dilated = AddTattooDilateColourPasses(GraphBuilder, Source, InDilateRings);
				const FRDGTextureRef Encoded = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(Width, Height), PF_R8G8B8A8, FClearValueBinding::None,
					TexCreate_ShaderResource | TexCreate_UAV), TEXT("TattooBuilder.SaveEncoded"));
				constexpr bool bBGRA = true;
				AddTattooEncodeSRGB8Pass(GraphBuilder, Dilated, Encoded, bBGRA);
				AddEnqueueCopyPass(GraphBuilder, &Readback, Encoded);
				GraphBuilder.SetTextureAccessFinal(Source, ERHIAccess::SRVMask);
				GraphBuilder.Execute();
			}
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			const double CopyStart = FPlatformTime::Seconds();
			OutTimings.GpuMs = (CopyStart - GpuStart) * 1000.0;
			int32 RowPitchInPixels = 0;
			const uint8* Data = static_cast<const uint8*>(Readback.Lock(RowPitchInPixels));
			if (Data)
			{
				ParallelFor(Height, [&OutBGRA, Data, Width, RowPitchInPixels](int32 InRow)
				{
					FMemory::Memcpy(OutBGRA.GetData() + int64(InRow) * Width * 4, Data + int64(InRow) * RowPitchInPixels * 4, Width * 4);
				});
				Readback.Unlock();
				bRead = true;
			}
			OutTimings.CopyMs = (FPlatformTime::Seconds() - CopyStart) * 1000.0;
		});
		FlushRenderingCommands();
		ScheduleReadbackRelease();
		return bRead;
	}
}

UTexture2D* FCharacterTattooBuilderEditorServices::SaveOutputTexture(const FOutputTextureSaveRequest& InRequest, FText& OutError)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::OutputPrivate;

	OutError = FText::GetEmpty();
	UTextureRenderTarget2D* Source = InRequest.Source;
	if (!IsValid(Source))
	{
		OutError = LOCTEXT("SaveNoSource", "There is no tattoo render target to save.");
		return nullptr;
	}
	if (InRequest.Name.IsNone())
	{
		OutError = LOCTEXT("SaveNoName", "The tattoo texture has no name.");
		return nullptr;
	}
	const int32 Width = static_cast<int32>(Source->SizeX);
	const int32 Height = static_cast<int32>(Source->SizeY);
	FTextureRenderTargetResource* Resource = Source->GameThread_GetRenderTargetResource();
	TArray<FLinearColor> Pixels;
	if (Width <= 0 || Height <= 0 || !Resource || !UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputLinear(Resource, Pixels) || Pixels.Num() != Width * Height)
	{
		OutError = FText::Format(LOCTEXT("SaveReadback", "The tattoo render target '{0}' could not be read back."), FText::FromString(Source->GetName()));
		return nullptr;
	}

	// Colour: sRGB BGRA8 (RGB = colour, A = coverage), so sampling decodes back to the render target's linear values.
	// Alpha: linear G8 from the coverage (R; every output format has it there).
	TArray64<uint8> Bytes;
	if (InRequest.bSRGB)
	{
		EncodeBGRA8(Pixels, Width, Height, Bytes);
	}
	else
	{
		Bytes.SetNumUninitialized(int64(Width) * Height);
		uint8* Out = Bytes.GetData();
		ParallelFor(Height, [&Pixels, Out, Width](int32 InRow)
		{
			for (int32 Index = InRow * Width; Index < (InRow + 1) * Width; ++Index)
			{
				Out[Index] = static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Pixels[Index].R, 0.f, 1.f) * 255.f));
			}
		});
	}
	FOutputTextureDesc Desc;
	Desc.Outer = InRequest.Outer;
	Desc.Name = InRequest.Name;
	Desc.Width = Width;
	Desc.Height = Height;
	Desc.bSRGB = InRequest.bSRGB;
	Desc.bHighQualityCompression = InRequest.bHighQualityCompression;
	UTexture2D* Texture = MakeOutputTexture(Desc, MoveTemp(Bytes));
	UE_LOGF(LogCharacterTattooBuilderOutputs, Verbose, "Tattoo builder: saved '%ls' (%dx%d, %ls) as '%ls'", *Source->GetName(), Width, Height,
		InRequest.bSRGB ? TEXT("sRGB colour") : TEXT("linear alpha"), *Texture->GetPathName());
	return Texture;
}

bool FCharacterTattooBuilderEditorServices::SaveOutputTextures(const FOutputSaveRequest& InRequest, FSavedOutputTextures& OutTextures, FText& OutError) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::OutputPrivate;

	OutTextures = FSavedOutputTextures();
	OutError = FText::GetEmpty();
	if (!IsValid(InRequest.Color))
	{
		OutError = LOCTEXT("SaveNoSource", "There is no tattoo render target to save.");
		return false;
	}
	if (InRequest.ColorName.IsNone() || InRequest.AlphaName.IsNone())
	{
		OutError = LOCTEXT("SaveNoName", "The tattoo texture has no name.");
		return false;
	}
	const int32 Width = static_cast<int32>(InRequest.Color->SizeX);
	const int32 Height = static_cast<int32>(InRequest.Color->SizeY);
	const double StartSeconds = FPlatformTime::Seconds();
	TArray64<uint8> BGRA;
	bool bRead = false;
	bool bDilated = false;
	FReadbackTimings Timings;
	if (UE::CharacterEditTools::Shaders::IsTattooOutputShadersAvailable())
	{
		bRead = ReadColorAsBGRA8(InRequest.Color, FMath::Clamp(InRequest.DilateRings, 0, 64), BGRA, Timings);
		bDilated = bRead;
	}
	else
	{
		// No GPU encode here: the format-aware CPU readback, without dilation.
		FTextureRenderTargetResource* Resource = InRequest.Color->GameThread_GetRenderTargetResource();
		TArray<FLinearColor> Pixels;
		bRead = Resource && UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputLinear(Resource, Pixels) && Pixels.Num() == Width * Height;
		if (bRead)
		{
			EncodeBGRA8(Pixels, Width, Height, BGRA);
		}
	}
	if (!bRead)
	{
		OutError = FText::Format(LOCTEXT("SaveReadback", "The tattoo render target '{0}' could not be read back."), FText::FromString(InRequest.Color->GetName()));
		return false;
	}
	const double ReadSeconds = FPlatformTime::Seconds();

	// Alpha: linear G8 = the colour map's A (coverage), the same bytes the coverage map holds.
	TArray64<uint8> Gray;
	Gray.SetNumUninitialized(int64(Width) * Height);
	ParallelFor(Height, [&BGRA, &Gray, Width](int32 InRow)
	{
		const uint8* In = BGRA.GetData() + int64(InRow) * Width * 4;
		uint8* Out = Gray.GetData() + int64(InRow) * Width;
		for (int32 X = 0; X < Width; ++X)
		{
			Out[X] = In[X * 4 + 3];
		}
	});
	const double SplitSeconds = FPlatformTime::Seconds();
	FOutputTextureDesc ColorDesc;
	ColorDesc.Outer = InRequest.Outer;
	ColorDesc.Name = InRequest.ColorName;
	ColorDesc.Width = Width;
	ColorDesc.Height = Height;
	ColorDesc.bSRGB = true;
	ColorDesc.bHighQualityCompression = InRequest.bHighQualityCompression;
	FOutputTextureDesc AlphaDesc = ColorDesc;
	AlphaDesc.Name = InRequest.AlphaName;
	AlphaDesc.bSRGB = false;
	AlphaDesc.bHighQualityCompression = false;
	OutTextures.Color = MakeOutputTexture(ColorDesc, MoveTemp(BGRA));
	OutTextures.Alpha = MakeOutputTexture(AlphaDesc, MoveTemp(Gray));
	if (!OutTextures.Color || !OutTextures.Alpha)
	{
		OutError = FText::Format(LOCTEXT("SaveCreateTextures", "The tattoo textures for '{0}' could not be created."), FText::FromString(InRequest.Color->GetName()));
		return false;
	}
	const double EndSeconds = FPlatformTime::Seconds();
	UE_LOGF(LogCharacterTattooBuilderOutputs, Verbose,
		"Tattoo builder: saved '%ls' (%dx%d, dilated %d rings: %ls) as '%ls' + '%ls' in %.1f ms (read %.1f ms: GPU dilate + encode + readback %.1f ms, copy %.1f ms; alpha split %.1f ms; textures %.1f ms)",
		*InRequest.Color->GetName(), Width, Height, bDilated ? InRequest.DilateRings : 0, bDilated ? TEXT("GPU") : TEXT("CPU, no dilation"), *OutTextures.Color->GetPathName(),
		*OutTextures.Alpha->GetPathName(), (EndSeconds - StartSeconds) * 1000.0, (ReadSeconds - StartSeconds) * 1000.0, Timings.GpuMs, Timings.CopyMs, (SplitSeconds - ReadSeconds) * 1000.0,
		(EndSeconds - SplitSeconds) * 1000.0);
	return true;
}

bool FCharacterTattooBuilderEditorServices::ApplyOutputsToMaterial(UMaterialInstanceConstant* InMaterial, const FCharacterTattooBuilderMaterialBinding& InBinding,
	const FMaterialOutputs& InOutputs, FText& OutError) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::OutputPrivate;

	OutError = FText::GetEmpty();
	if (!IsValid(InMaterial))
	{
		OutError = LOCTEXT("ApplyNoMaterial", "There is no material instance to bind the tattoos to.");
		return false;
	}
	if (InOutputs.bHasContent && (!InOutputs.Color || !InOutputs.Alpha))
	{
		OutError = FText::Format(LOCTEXT("ApplyNoTextures", "The tattoo maps for '{0}' are missing."), FText::FromString(InMaterial->GetName()));
		return false;
	}

	// Same rules as the live MID binding (UE::CharacterEditTools::Tattoo::BindSurface): with content the maps, the constant
	// textures and the active scalars; without, the clear texture on the alpha parameter, no colour override, inactive scalars.
	if (InOutputs.bHasContent)
	{
		// Tattoos never vanish silently: without the map parameters the tattoos could not show. Refused before anything is
		// written, naming the material and the parameters.
		TArray<FString> MissingMaps;
		for (const FName Name : { InBinding.ColorTextureParameter, InBinding.AlphaTextureParameter })
		{
			if (Name.IsNone() || !HasTextureParameter(InMaterial, Name))
			{
				MissingMaps.Add(Name.IsNone() ? FString(TEXT("(none set in the tattoo builder mapping)")) : Name.ToString());
			}
		}
		if (!MissingMaps.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("ApplyMissingParameters", "Material '{0}' has no tattoo texture parameter {1}; the tattoos can't be shown on it."),
				FText::FromString(InMaterial->GetPathName()), FText::FromString(FString::Join(MissingMaps, TEXT(", "))));
			return false;
		}
	}
	TArray<FName> Missing;
	if (InOutputs.bHasContent)
	{
		SetTexture(InMaterial, InBinding.ColorTextureParameter, InOutputs.Color, Missing);
		SetTexture(InMaterial, InBinding.AlphaTextureParameter, InOutputs.Alpha, Missing);
	}
	else
	{
		SetTexture(InMaterial, InBinding.AlphaTextureParameter, InBinding.ClearTexture.LoadSynchronous(), Missing);
	}
	for (const TPair<FName, TSoftObjectPtr<UTexture>>& Constant : InBinding.ConstantTextures)
	{
		SetTexture(InMaterial, Constant.Key, Constant.Value.LoadSynchronous(), Missing);
	}
	SetScalars(InMaterial, InOutputs.bHasContent ? InBinding.ScalarsWhenActive : InBinding.ScalarsWhenInactive, Missing);

	if (!Missing.IsEmpty())
	{
		const FString MissingNames = FString::JoinBy(Missing, TEXT(", "), [](const FName InName)
		{
			return InName.ToString();
		});
		if (InOutputs.bHasContent)
		{
			UE_LOGF(LogCharacterTattooBuilderOutputs, Warning, "Tattoo builder: material '%ls' lacks the tattoo parameter(s) %ls; they are not bound",
				*InMaterial->GetPathName(), *MissingNames);
		}
		else
		{
			UE_LOGF(LogCharacterTattooBuilderOutputs, Verbose, "Tattoo builder: material '%ls' lacks the tattoo parameter(s) %ls; they are not bound",
				*InMaterial->GetPathName(), *MissingNames);
		}
	}

	// Only parameter values changed (no static switch): PostEditChange propagates them; no forced static permutation update.
	InMaterial->PostEditChange();
	return true;
}

#undef LOCTEXT_NAMESPACE
