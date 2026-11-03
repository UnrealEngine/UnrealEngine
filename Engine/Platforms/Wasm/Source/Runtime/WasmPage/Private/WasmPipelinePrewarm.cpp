// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 Wasm: record and prewarm the web RHI's render and compute pipelines.
// The web RHI compiles a render pipeline asynchronously at its first draw and skips that draw until the browser has compiled
// it (r.WebGPU.AsyncPipelines), so whatever appears for the first time (a menu, a HUD element, an effect) is missing for a few
// frames: the UI flickers. The RHI can record every pipeline it creates (-WebGPUPipelineRecord) and compile one from such a
// record before it is drawn (WebGPUPipelinePrewarm.h); this file is the driver between the two, for every Wasm game.
//
// Record: run with -WebGPUPipelineRecord. Each new pipeline is logged as "UE_PIPELINE <shader format> <json>", so a harness
//   run's console log holds the list; Engine/Platforms/Wasm/Build/Tools/web/pipeline_list.py merges such logs into
//   <Project>/Build/Wasm/PipelinePrewarm/PipelinePrewarm-<shader format>.jsonl.
// Replay: UAT stages those lists loose as <Project>/Content/PipelinePrewarm-<shader format>.jsonl, one per renderer tier (the
//   desktop tier's is fetched only by a desktop-tier player). At the end of engine init, before the startup map loads, the
//   running tier's list is read and each pipeline is rebuilt (shaders from the shader library by hash, states from the
//   recorded values) and handed to the RHI, which compiles it asynchronously during the load.
// Report: every few seconds, the draws skipped because their pipeline was still compiling ("Wasm pipelines: ...").

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PipelineStateCache.h"
#include "RHI.h"
#include "RHIShaderFormatDefinitions.inl"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ShaderCodeLibrary.h"
#include <atomic>

#if PLATFORM_WASM

#include "WebGPUPipelinePrewarm.h"

DEFINE_LOG_CATEGORY_STATIC(LogWasmPipelines, Log, All);

namespace UE::WasmPage::PipelinePrewarm
{
	static int32 GPrewarm = 1;
	static FAutoConsoleVariableRef CVarPrewarm(
		TEXT("Wasm.PipelinePrewarm"),
		GPrewarm,
		TEXT("1 (default): at the end of engine init, compile the pipelines of the running tier's staged list ")
		TEXT("(<Project>/Content/PipelinePrewarm-<shader format>.jsonl) before their first draw. 0: no prewarm (set it on the command line: ")
		TEXT("-ini:Engine:[ConsoleVariables]:Wasm.PipelinePrewarm=0)"));

	static float GReportSeconds = 5.0f;
	static FAutoConsoleVariableRef CVarReportSeconds(
		TEXT("Wasm.PipelineReportSeconds"),
		GReportSeconds,
		TEXT("How often to log draws skipped because their pipeline was still compiling, when that count changed (default 5 s; 0: never)"));

	static FString ShaderFormatName()
	{
		return LegacyShaderPlatformToShaderFormat(GMaxRHIShaderPlatform).ToString();
	}

	static FString ListPath(const FString& ShaderFormat)
	{
		return FPaths::ProjectContentDir() / FString::Printf(TEXT("PipelinePrewarm-%s.jsonl"), *ShaderFormat);
	}

	/** The record's shader hash: the hash's bytes as hex (WebGPUPipelines.cpp HashText) */
	static bool ParseShaderHash(const FString& Hex, FShaderHash& Out)
	{
		if (Hex.Len() != int32(sizeof(FShaderHash)) * 2)
		{
			return false;
		}
		return HexToBytes(Hex, reinterpret_cast<uint8*>(&Out)) == int32(sizeof(FShaderHash));
	}

	static TArray<uint32> Words(const TSharedPtr<FJsonObject>& Line, const TCHAR* Field)
	{
		TArray<uint32> Out;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Line->TryGetArrayField(Field, Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				Out.Add(uint32(Value->AsNumber()));
			}
		}
		return Out;
	}

	/** A field holding one array per stage ("layouts", "storage"): stage Stage's numbers */
	static TArray<uint32> StageWords(const TSharedPtr<FJsonObject>& Line, const TCHAR* Field, int32 Stage)
	{
		TArray<uint32> Out;
		const TArray<TSharedPtr<FJsonValue>>* Stages = nullptr;
		if (Line->TryGetArrayField(Field, Stages) && Stages->IsValidIndex(Stage))
		{
			for (const TSharedPtr<FJsonValue>& Value : (*Stages)[Stage]->AsArray())
			{
				Out.Add(uint32(Value->AsNumber()));
			}
		}
		return Out;
	}

	static void AddStoragePairs(const TArray<uint32>& Flat, TArray<TPair<uint32, uint32>>& Out)
	{
		for (int32 Index = 0; Index + 1 < Flat.Num(); Index += 2)
		{
			Out.Add({ Flat[Index], Flat[Index + 1] });
		}
	}

	struct FCounts
	{
		int32 Render = 0, Compute = 0, MissingShader = 0, Unusable = 0;
	};

	/** Render thread: one recorded render pipeline rebuilt and handed to the RHI */
	static void PrewarmRender(const TSharedPtr<FJsonObject>& Line, FCounts& Counts)
	{
		FShaderHash VSHash, PSHash;
		if (!ParseShaderHash(Line->GetStringField(TEXT("vs")), VSHash))
		{
			++Counts.Unusable;
			return;
		}
		FWebGPUPrewarmDesc Desc;
		FVertexShaderRHIRef VS = FShaderCodeLibrary::CreateVertexShader(GMaxRHIShaderPlatform, VSHash);
		FPixelShaderRHIRef PS;
		const FString PSHex = Line->GetStringField(TEXT("ps"));
		if (!PSHex.IsEmpty())
		{
			if (!ParseShaderHash(PSHex, PSHash))
			{
				++Counts.Unusable;
				return;
			}
			PS = FShaderCodeLibrary::CreatePixelShader(GMaxRHIShaderPlatform, PSHash);
		}
		if (!VS || (!PSHex.IsEmpty() && !PS))
		{
			++Counts.MissingShader;   // not in this build's shader library (the list is from an older cook)
			return;
		}

		FVertexDeclarationElementList Elements;
		const TArray<TSharedPtr<FJsonValue>>* ElementValues = nullptr;
		if (Line->TryGetArrayField(TEXT("elements"), ElementValues))
		{
			for (const TSharedPtr<FJsonValue>& Value : *ElementValues)
			{
				const TArray<TSharedPtr<FJsonValue>>& E = Value->AsArray();
				if (E.Num() >= 6)
				{
					Elements.Add(FVertexElement(uint8(E[0]->AsNumber()), uint8(E[1]->AsNumber()), EVertexElementType(int32(E[2]->AsNumber())),
						uint8(E[3]->AsNumber()), uint16(E[4]->AsNumber()), E[5]->AsNumber() != 0));
				}
			}
		}

		FGraphicsPipelineStateInitializer& Init = Desc.Init;
		Init.BoundShaderState.VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
		Init.BoundShaderState.VertexShaderRHI = VS;
		Init.BoundShaderState.PixelShaderRHI = PS;
		Init.PrimitiveType = EPrimitiveType(int32(Line->GetNumberField(TEXT("prim"))));

		// The states from the recorded values (the RHI keys pipelines by state content, so equal states meet the draw's)
		const TArray<uint32> Blend = Words(Line, TEXT("blend"));
		FBlendStateInitializerRHI BlendInit;
		if (Blend.Num() >= 2 + 7 * MaxSimultaneousRenderTargets)
		{
			BlendInit.bUseIndependentRenderTargetBlendStates = Blend[0] != 0;
			BlendInit.bUseAlphaToCoverage = Blend[1] != 0;
			for (int32 Target = 0; Target < MaxSimultaneousRenderTargets; ++Target)
			{
				const uint32* T = &Blend[2 + 7 * Target];
				FBlendStateInitializerRHI::FRenderTarget& RT = BlendInit.RenderTargets[Target];
				RT.ColorBlendOp = EBlendOperation(T[0]);
				RT.ColorSrcBlend = EBlendFactor(T[1]);
				RT.ColorDestBlend = EBlendFactor(T[2]);
				RT.AlphaBlendOp = EBlendOperation(T[3]);
				RT.AlphaSrcBlend = EBlendFactor(T[4]);
				RT.AlphaDestBlend = EBlendFactor(T[5]);
				RT.ColorWriteMask = EColorWriteMask(T[6]);
			}
		}
		FBlendStateRHIRef BlendState = RHICreateBlendState(BlendInit);

		FRasterizerStateInitializerRHI RasterInit;
		const TArray<TSharedPtr<FJsonValue>>* Raster = nullptr;
		if (Line->TryGetArrayField(TEXT("raster"), Raster) && Raster->Num() >= 6)
		{
			RasterInit.FillMode = ERasterizerFillMode(int32((*Raster)[0]->AsNumber()));
			RasterInit.CullMode = ERasterizerCullMode(int32((*Raster)[1]->AsNumber()));
			RasterInit.DepthClipMode = ERasterizerDepthClipMode(int32((*Raster)[2]->AsNumber()));
			RasterInit.bAllowMSAA = (*Raster)[3]->AsNumber() != 0;
			RasterInit.DepthBias = float((*Raster)[4]->AsNumber());
			RasterInit.SlopeScaleDepthBias = float((*Raster)[5]->AsNumber());
		}
		FRasterizerStateRHIRef RasterState = RHICreateRasterizerState(RasterInit);

		FDepthStencilStateInitializerRHI DepthInit;
		const TArray<uint32> DS = Words(Line, TEXT("ds"));
		if (DS.Num() >= 14)
		{
			DepthInit.bEnableDepthWrite = DS[0] != 0;
			DepthInit.DepthTest = ECompareFunction(DS[1]);
			DepthInit.bEnableFrontFaceStencil = DS[2] != 0;
			DepthInit.FrontFaceStencilTest = ECompareFunction(DS[3]);
			DepthInit.FrontFaceStencilFailStencilOp = EStencilOp(DS[4]);
			DepthInit.FrontFaceDepthFailStencilOp = EStencilOp(DS[5]);
			DepthInit.FrontFacePassStencilOp = EStencilOp(DS[6]);
			DepthInit.bEnableBackFaceStencil = DS[7] != 0;
			DepthInit.BackFaceStencilTest = ECompareFunction(DS[8]);
			DepthInit.BackFaceStencilFailStencilOp = EStencilOp(DS[9]);
			DepthInit.BackFaceDepthFailStencilOp = EStencilOp(DS[10]);
			DepthInit.BackFacePassStencilOp = EStencilOp(DS[11]);
			DepthInit.StencilReadMask = uint8(DS[12]);
			DepthInit.StencilWriteMask = uint8(DS[13]);
		}
		FDepthStencilStateRHIRef DepthState = RHICreateDepthStencilState(DepthInit);

		Init.BlendState = BlendState;
		Init.RasterizerState = RasterState;
		Init.DepthStencilState = DepthState;

		for (const uint32 Format : Words(Line, TEXT("colors")))
		{
			Desc.ColorFormats.Add(Format);
		}
		Desc.DepthFormat = uint32(Line->GetNumberField(TEXT("depth")));
		Desc.SampleCount = FMath::Max(1u, uint32(Line->GetNumberField(TEXT("samples"))));
		const TArray<uint32> Signatures = Words(Line, TEXT("sig"));
		for (int32 Stage = 0; Stage < 2; ++Stage)
		{
			Desc.Signatures[Stage] = Signatures.IsValidIndex(Stage) ? Signatures[Stage] : 0u;
			Desc.LayoutWords[Stage] = StageWords(Line, TEXT("layouts"), Stage);
			AddStoragePairs(StageWords(Line, TEXT("storage"), Stage), Desc.StorageFormats[Stage]);
		}
		// The prewarm keeps the shaders and states alive until the RHI's executor has run it
		WebGPUPrewarmRenderPipeline(Desc);
		++Counts.Render;
	}

	/** Render thread: one recorded compute pipeline rebuilt and handed to the RHI */
	static void PrewarmCompute(const TSharedPtr<FJsonObject>& Line, FCounts& Counts)
	{
		FShaderHash CSHash;
		if (!ParseShaderHash(Line->GetStringField(TEXT("cs")), CSHash))
		{
			++Counts.Unusable;
			return;
		}
		FWebGPUComputePrewarmDesc Desc;
		Desc.Shader = FShaderCodeLibrary::CreateComputeShader(GMaxRHIShaderPlatform, CSHash);
		if (!Desc.Shader)
		{
			++Counts.MissingShader;
			return;
		}
		Desc.Signature = uint32(Line->GetNumberField(TEXT("sig")));
		Desc.LayoutWords = Words(Line, TEXT("layout"));
		AddStoragePairs(Words(Line, TEXT("storage")), Desc.StorageFormats);
		WebGPUPrewarmComputePipeline(Desc);
		++Counts.Compute;
	}

	/** The list being replayed: parsed at the end of engine init, its shaders preloaded, built a few frames later */
	struct FReplay
	{
		FString ShaderFormat;
		TArray<TSharedPtr<FJsonObject>> Lines;
		TArray<FShaderHash> Preloaded;   // each holds a preload reference until the pipelines are built
		int32 OtherLevers = 0;
		double StartSeconds = 0.0;
	};
	/** Set once a prewarm was queued: the RHI's prewarm statistics are logged once its render pipelines have compiled */
	static std::atomic<bool> GPrewarmQueued{false};


	static void PreloadHash(const FString& Hex, FReplay& Replay, TSet<FShaderHash>& Seen)
	{
		FShaderHash Hash;
		if (!Hex.IsEmpty() && ParseShaderHash(Hex, Hash) && !Seen.Contains(Hash))
		{
			Seen.Add(Hash);
			// The shader library creates a shader only from a preloaded group (FIoStoreShaderCodeArchive::CreateShader); a
			// material's shader map preloads its groups, a pipeline rebuilt by hash has to do it itself
			if (FShaderCodeLibrary::ContainsShaderCode(Hash) && FShaderCodeLibrary::PreloadShader(Hash, nullptr))
			{
				Replay.Preloaded.Add(Hash);
			}
		}
	}

	/** End of engine init (the shader library is open, the startup map not loaded yet): read the running tier's list and
	 *  start reading its shaders */
	static void Replay()
	{
		if (GPrewarm == 0 || FParse::Param(FCommandLine::Get(), TEXT("WebGPUPipelineRecord")))
		{
			return;   // a recording run starts cold, so that it records every pipeline
		}
		TUniquePtr<FReplay> Replay = MakeUnique<FReplay>();
		Replay->ShaderFormat = ShaderFormatName();
		Replay->StartSeconds = FPlatformTime::Seconds();
		const FString Path = ListPath(Replay->ShaderFormat);
		TArray<FString> Texts;
		if (!FFileHelper::LoadFileToStringArray(Texts, *Path))
		{
			UE_LOG(LogWasmPipelines, Display, TEXT("Wasm pipeline prewarm: no list for %s (%s)"), *Replay->ShaderFormat, *Path);
			return;
		}
		TSet<FShaderHash> Seen;
		for (const FString& Text : Texts)
		{
			TSharedPtr<FJsonObject> Line;
			if (Text.IsEmpty() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Line) || !Line.IsValid())
			{
				continue;
			}
			// A line recorded under other submit levers has other layouts (WebGPUPipelines.cpp LeverSet); the default set is ""
			FString Levers;
			if (Line->TryGetStringField(TEXT("levers"), Levers) && !Levers.IsEmpty())
			{
				++Replay->OtherLevers;
				continue;
			}
			PreloadHash(Line->GetStringField(Line->HasField(TEXT("cs")) ? TEXT("cs") : TEXT("vs")), *Replay, Seen);
			if (!Line->HasField(TEXT("cs")))
			{
				PreloadHash(Line->GetStringField(TEXT("ps")), *Replay, Seen);
			}
			Replay->Lines.Add(MoveTemp(Line));
		}
		UE_LOG(LogWasmPipelines, Display, TEXT("Wasm pipeline prewarm: %s: %d pipelines in the list, %d shaders preloading"),
			*Replay->ShaderFormat, Replay->Lines.Num(), Replay->Preloaded.Num());
		// Built on the render thread right away: the startup map loads on the game thread next, with no frame in between, so
		// the render thread waits for the shader reads while the game thread loads the map, and the browser compiles the
		// pipelines during the load
		ENQUEUE_RENDER_COMMAND(WasmPipelinePrewarm)([Replay = MoveTemp(Replay)](FRHICommandListImmediate&)
		{
			const double Start = FPlatformTime::Seconds();
			FCounts Counts;
			for (const TSharedPtr<FJsonObject>& Line : Replay->Lines)
			{
				if (Line->HasField(TEXT("cs")))
				{
					PrewarmCompute(Line, Counts);
				}
				else
				{
					PrewarmRender(Line, Counts);
				}
			}
			// The pipelines hold their shaders now; the library keeps them as long as something does
			for (const FShaderHash& Hash : Replay->Preloaded)
			{
				FShaderCodeLibrary::ReleasePreloadedShader(Hash);
			}
			UE_LOG(LogWasmPipelines, Display, TEXT("Wasm pipeline prewarm: %s: %d render and %d compute pipelines queued in %.1f ms, %.2f s after engine init (%d shaders not in this build, %d unusable lines, %d lines under other levers)"),
				*Replay->ShaderFormat, Counts.Render, Counts.Compute, (FPlatformTime::Seconds() - Start) * 1000.0, FPlatformTime::Seconds() - Replay->StartSeconds,
				Counts.MissingShader, Counts.Unusable, Replay->OtherLevers);
			GPrewarmQueued = true;
		});
	}

	/** Game thread: once the queued prewarm's render pipelines have compiled, the RHI's statistics (created, skipped and why) */
	static void TickReplay()
	{
		// The RHI's executor takes the queued prewarms over the next frames: wait some before reading "nothing compiling"
		static int32 FramesSinceQueued = 0;
		if (GPrewarmQueued && ++FramesSinceQueued >= 60 && WebGPUPendingRenderPipelines() == 0)
		{
			GPrewarmQueued = false;
			int32 Queued = 0, Created = 0, Skipped = 0;
			WebGPUPrewarmStats(Queued, Created, Skipped);   // logs "WebGPU prewarm: ..."
		}
	}

	/** -WebGPUPipelineRecord: the RHI's new lines into the log, one "UE_PIPELINE <shader format> <json>" each */
	static void FlushRecorded()
	{
		TArray<FString> Lines;
		WebGPUTakeRecordedPipelines(Lines);
		if (Lines.Num() == 0)
		{
			return;
		}
		const FString ShaderFormat = ShaderFormatName();
		for (const FString& Line : Lines)
		{
			UE_LOG(LogWasmPipelines, Display, TEXT("UE_PIPELINE %s %s"), *ShaderFormat, *Line);
		}
	}

	/** Game thread, each frame: the record's flush and the skipped-draw report */
	static void OnEndFrame()
	{
		static const bool bRecord = FParse::Param(FCommandLine::Get(), TEXT("WebGPUPipelineRecord"));
		if (bRecord)
		{
			FlushRecorded();
		}
		TickReplay();
		static double LastReport = 0.0;
		static int32 LastSkipped = 0;
		const double Now = FPlatformTime::Seconds();
		if (GReportSeconds > 0.0f && Now - LastReport >= GReportSeconds)
		{
			LastReport = Now;
			const int32 Skipped = WebGPUDrawsSkippedPending();
			if (Skipped != LastSkipped)
			{
				UE_LOG(LogWasmPipelines, Display, TEXT("Wasm pipelines: %d draws skipped while their pipeline compiled (%d since the last report); %d render pipelines compiling, %d of them wanted by a draw"),
					Skipped, Skipped - LastSkipped, WebGPUPendingRenderPipelines(), WebGPUWantedRenderPipelines());
				LastSkipped = Skipped;
			}
		}
	}

	static FDelayedAutoRegisterHelper GRegister(EDelayedRegisterRunPhase::ObjectSystemReady, []()
	{
		FCoreDelegates::GetOnPostEngineInit().AddStatic(&Replay);
		FCoreDelegates::OnEndFrame.AddStatic(&OnEndFrame);
	});
}

#endif // PLATFORM_WASM
