// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakeStreaming.h"

#include "MaterialBakeToolLog.h"

#include "AssetCompilingManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "ContentStreaming.h"
#include "Logging/StructuredLog.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "TextureCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"

namespace UE::MaterialBakeTool::Private
{
namespace
{
#if WITH_DEV_AUTOMATION_TESTS
	int32 SimulatedMaxResidentTextures = INDEX_NONE;
#endif

	FString GetSizeText(int32 SizeX, int32 SizeY)
	{
		return FString::Printf(TEXT("%dx%d"), SizeX, SizeY);
	}

	/** Size of a mip of the texture's built data, or 0x0 if it has none. */
	FIntPoint GetMipSize(const UTexture2D& Texture, int32 MipIndex)
	{
		const FTexturePlatformData* PlatformData = Texture.GetPlatformData();
		if (PlatformData == nullptr || !PlatformData->Mips.IsValidIndex(MipIndex))
		{
			return FIntPoint::ZeroValue;
		}
		return FIntPoint(PlatformData->Mips[MipIndex].SizeX, PlatformData->Mips[MipIndex].SizeY);
	}

	/**
	 * Check one texture once streaming has settled.
	 *
	 * Returns false and fills OutProblem if it isn't at full resolution.
	 */
	bool VerifyTexture(UTexture& Texture, FResidencyProblem& OutProblem)
	{
		if (Texture.IsCompiling())
		{
			OutProblem.Reason = TEXT("it's still compiling, so it would bake as a placeholder texture");
			return false;
		}

		UTexture2D* Texture2D = Cast<UTexture2D>(&Texture);
		if (Texture2D == nullptr)
		{
			// Only 2D textures stream by mip here. Other kinds, such as render targets and cube maps, are
			// always fully resident.
			return true;
		}

		const FStreamableRenderResourceState State = Texture2D->GetStreamableResourceState();

		if (!State.IsValid())
		{
			OutProblem.Reason = TEXT("it has no render resource");
			return false;
		}

		if (State.AssetLODBias > 0)
		{
			// These mips aren't part of the render resource at all: the texture's LOD bias, its texture
			// group or a maximum size drops them, as a cook would. Streaming can't bring them back.
			const FIntPoint FullSize = GetMipSize(*Texture2D, 0);
			const FIntPoint UsedSize = GetMipSize(*Texture2D, State.AssetLODBias);
			OutProblem.Reason = FString::Printf(
				TEXT("its LOD bias or texture group settings drop its top %d mip(s), so it's used at %s instead of %s. Set its LOD Bias to 0, or use a texture group that keeps every mip for this platform"),
				State.AssetLODBias, *GetSizeText(UsedSize.X, UsedSize.Y), *GetSizeText(FullSize.X, FullSize.Y));
			return false;
		}

		if (State.NumResidentLODs < State.MaxNumLODs)
		{
			const FIntPoint FullSize = GetMipSize(*Texture2D, 0);
			const FIntPoint ResidentSize = GetMipSize(*Texture2D, State.LODCountToAssetFirstLODIdx(State.NumResidentLODs));

			if (State.NumNonOptionalLODs < State.MaxNumLODs && !Texture2D->DoesMipDataExist(State.AssetLODBias))
			{
				OutProblem.Reason = FString::Printf(
					TEXT("its top mips are optional and aren't installed, so only %s of %s is available"),
					*GetSizeText(ResidentSize.X, ResidentSize.Y), *GetSizeText(FullSize.X, FullSize.Y));
				return false;
			}

			OutProblem.Reason = FString::Printf(
				TEXT("only %s of %s streamed in, probably because the texture streaming pool is full"),
				*GetSizeText(ResidentSize.X, ResidentSize.Y), *GetSizeText(FullSize.X, FullSize.Y));
			OutProblem.bRetryable = true;
			return false;
		}

		return true;
	}

	void RequestFullResidency(UTexture2D& Texture)
	{
		if (Texture.IsStreamable())
		{
			Texture.StreamIn(FStreamableRenderResourceState::MAX_LOD_COUNT, /*bHighPrio*/ true);
		}
	}

	/**
	 * Start any texture rebuilds that streaming has queued, and wait for them.
	 *
	 * In the editor, a texture whose streamed mips can't be fetched from the derived data cache queues a
	 * deferred rebuild instead of streaming them, and that rebuild only starts when the compiling manager
	 * next ticks.
	 *
	 * Returns true if any texture was rebuilt, so its new resource needs asking for its mips again.
	 */
	bool FinishQueuedRebuilds(TConstArrayView<TWeakObjectPtr<UTexture>> Textures)
	{
		FAssetCompilingManager::Get().ProcessAsyncTasks();

		TArray<UTexture*> Compiling;
		for (const TWeakObjectPtr<UTexture>& Texture : Textures)
		{
			UTexture* LiveTexture = Texture.Get();
			if (LiveTexture != nullptr && LiveTexture->IsCompiling())
			{
				Compiling.Add(LiveTexture);
			}
		}

		if (Compiling.IsEmpty())
		{
			return false;
		}

		UE_LOGFMT(LogMaterialBakeTool, Verbose, "Waiting for {Count} source texture(s) to rebuild before streaming their mips", Compiling.Num());
		FTextureCompilingManager::Get().FinishCompilation(Compiling);

		// Finishing compilation runs other code, which may have destroyed a texture.
		for (const TWeakObjectPtr<UTexture>& Texture : Textures)
		{
			UTexture2D* Texture2D = Cast<UTexture2D>(Texture.Get());
			if (Texture2D != nullptr && Compiling.Contains(Texture2D))
			{
				RequestFullResidency(*Texture2D);
			}
		}
		return true;
	}

	bool AreAllResident(TConstArrayView<UTexture*> Textures)
	{
		FResidencyProblem Problem;
		for (UTexture* Texture : Textures)
		{
			if (Texture != nullptr && !VerifyTexture(*Texture, Problem))
			{
				return false;
			}
		}
		return true;
	}
}

TArray<UTexture*> GetBakeSourceTextures(const UMaterialInterface& Material)
{
	TArray<UTexture*> Textures;
	Material.GetUsedTextures(Textures);
	Textures.RemoveAll([](const UTexture* Texture)
	{
		return Texture == nullptr;
	});
	return Textures;
}

FString GetCookedResolutionLoss(const UTexture& Texture)
{
	const UTexture2D* Texture2D = Cast<UTexture2D>(&Texture);
	if (Texture2D == nullptr || !Texture2D->GetPackage()->HasAnyPackageFlags(PKG_Cooked))
	{
		return FString();
	}

	const FIntPoint ImportedSize = Texture2D->GetImportedSize();
	const FIntPoint CookedSize = GetMipSize(*Texture2D, 0);
	const bool bHasSizes = CookedSize.X > 0 && CookedSize.Y > 0;
	if (!bHasSizes || (CookedSize.X >= ImportedSize.X && CookedSize.Y >= ImportedSize.Y))
	{
		return FString();
	}

	return FString::Printf(
		TEXT("its cooked data is %s, smaller than its imported size of %s, because cooking dropped its top mips for its LOD bias, texture group or maximum size"),
		*GetSizeText(CookedSize.X, CookedSize.Y), *GetSizeText(ImportedSize.X, ImportedSize.Y));
}

FScopedFullResidency::FScopedFullResidency(TConstArrayView<UTexture*> InTextures)
{
	Textures.Reserve(InTextures.Num());
	TexturePaths.Reserve(InTextures.Num());
	for (UTexture* Texture : InTextures)
	{
		Textures.Emplace(Texture);
		TexturePaths.Add(GetPathNameSafe(Texture));
	}

	TArray<UTexture*> LiveTextures = GetLiveTextures();

	// A compiling texture renders as a placeholder, and its streaming state isn't known until it finishes.
	FTextureCompilingManager::Get().FinishCompilation(LiveTextures);

	// Finishing compilation runs other code, which may have destroyed a texture.
	LiveTextures = GetLiveTextures();

	for (UTexture* Texture : LiveTextures)
	{
		UTexture2D* Texture2D = Cast<UTexture2D>(Texture);
		if (Texture2D == nullptr)
		{
			continue;
		}

		FSavedFlags& Saved = SavedFlags.AddDefaulted_GetRef();
		Saved.Texture = Texture2D;
		Saved.bForceMiplevelsToBeResident = Texture2D->bForceMiplevelsToBeResident;
		Saved.bIgnoreStreamingMipBias = Texture2D->bIgnoreStreamingMipBias;
		Saved.bIgnoreDynamicMipBias = Texture2D->bIgnoreDynamicMipBias;

		Texture2D->bForceMiplevelsToBeResident = true;
		Texture2D->bIgnoreStreamingMipBias = true;
		Texture2D->bIgnoreDynamicMipBias = true;

		RequestFullResidency(*Texture2D);
	}
}

FScopedFullResidency::~FScopedFullResidency()
{
	for (const FSavedFlags& Saved : SavedFlags)
	{
		if (UTexture2D* Texture2D = Saved.Texture.Get())
		{
			Texture2D->bForceMiplevelsToBeResident = Saved.bForceMiplevelsToBeResident;
			Texture2D->bIgnoreStreamingMipBias = Saved.bIgnoreStreamingMipBias;
			Texture2D->bIgnoreDynamicMipBias = Saved.bIgnoreDynamicMipBias;
		}
	}
}

TArray<UTexture*> FScopedFullResidency::GetLiveTextures() const
{
	TArray<UTexture*> LiveTextures;
	LiveTextures.Reserve(Textures.Num());
	for (const TWeakObjectPtr<UTexture>& Texture : Textures)
	{
		if (UTexture* LiveTexture = Texture.Get())
		{
			LiveTextures.Add(LiveTexture);
		}
	}
	return LiveTextures;
}

TArray<FResidencyProblem> FScopedFullResidency::WaitAndVerify(double TimeoutSeconds) const
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	constexpr float StreamingWaitSeconds = 0.1f;
	while (true)
	{
		// Streaming and rebuilding run other code, which may destroy a texture, so this looks the textures
		// up again on every pass.
		const int32 NumPending = IStreamingManager::Get().StreamAllResources(StreamingWaitSeconds);
		if (AreAllResident(GetLiveTextures()) || FPlatformTime::Seconds() >= Deadline)
		{
			break;
		}

		if (FinishQueuedRebuilds(Textures))
		{
			continue;
		}

		// Nothing streaming or rebuilding and still not resident: the streamer won't do any more.
		if (NumPending == 0)
		{
			break;
		}

		// Stream-in updates finish with tasks queued on the game thread.
		//
		// When the bake is itself running inside a game thread task, the task graph can't be entered
		// again, so those tasks wait until that task returns.
		if (!FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread))
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
	}

	TArray<FResidencyProblem> Problems;

#if WITH_DEV_AUTOMATION_TESTS
	if (SimulatedMaxResidentTextures != INDEX_NONE && Textures.Num() > SimulatedMaxResidentTextures)
	{
		FResidencyProblem& Problem = Problems.AddDefaulted_GetRef();
		Problem.TextureIndex = Textures.Num() - 1;
		Problem.TexturePath = TexturePaths.Last();
		Problem.Reason = TEXT("simulated streaming pressure");
		Problem.bRetryable = true;
		return Problems;
	}
#endif

	for (int32 TextureIndex = 0; TextureIndex < Textures.Num(); ++TextureIndex)
	{
		if (Textures[TextureIndex].IsExplicitlyNull())
		{
			continue;
		}

		FResidencyProblem Problem;
		Problem.TextureIndex = TextureIndex;
		Problem.TexturePath = TexturePaths[TextureIndex];

		UTexture* Texture = Textures[TextureIndex].Get();
		if (Texture == nullptr)
		{
			Problem.Reason = TEXT("it was destroyed before its mips could be checked");
			Problems.Add(MoveTemp(Problem));
			continue;
		}

		if (!VerifyTexture(*Texture, Problem))
		{
			Problems.Add(MoveTemp(Problem));
		}

		if (const UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
		{
			UE_LOGFMT(LogMaterialBakeTool, Verbose, "Source texture {Texture}: {SizeX}x{SizeY}, {Resident}/{Total} mips resident",
				Texture2D->GetPathName(), Texture2D->GetSizeX(), Texture2D->GetSizeY(), Texture2D->GetNumResidentMips(), Texture2D->GetNumMips());
		}
	}
	return Problems;
}

#if WITH_DEV_AUTOMATION_TESTS
FScopedSimulateStreamingPressure::FScopedSimulateStreamingPressure(int32 MaxTextures)
{
	check(SimulatedMaxResidentTextures == INDEX_NONE);
	SimulatedMaxResidentTextures = MaxTextures;
}

FScopedSimulateStreamingPressure::~FScopedSimulateStreamingPressure()
{
	SimulatedMaxResidentTextures = INDEX_NONE;
}
#endif
}
