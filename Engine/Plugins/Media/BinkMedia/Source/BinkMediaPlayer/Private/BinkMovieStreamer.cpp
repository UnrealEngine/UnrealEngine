// Copyright Epic Games Tools LLC
//   Licenced under the Unreal Engine EULA

#include "BinkMovieStreamer.h"

#include "BinkMediaPlayerPrivate.h"
#include "BinkMediaPlayer.h"
#include "BinkMoviePlayerSettings.h"

#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "BinkUE.h"

DEFINE_LOG_CATEGORY(LogBinkMoviePlayer);

FBinkMovieStreamer::FBinkMovieStreamer()
	: bnk()
	, bink_textures()
{
	MovieViewport = MakeShareable(new FMovieViewport());
	PlaybackType = MT_Normal;
	bPlaylistFinishing = false;
	bPlaylistOutroRequested.store(false, std::memory_order_relaxed);
}

FBinkMovieStreamer::~FBinkMovieStreamer()
{
	CloseMovie();
	Cleanup();

	FlushRenderingCommands();
	TextureFreeList.Empty();
}

bool FBinkMovieStreamer::Init(const TArray<FString>& MoviePaths, TEnumAsByte<EMoviePlaybackType> inPlaybackType)
{
	if (MoviePaths.Num() == 0)
	{
		return false;
	}
	MovieIndex   = -1;
	PlaybackType = inPlaybackType;
	StoredMoviePaths = MoviePaths;

	// Streamers are reused across plays, so a request left over from the previous playlist would end this one early.
	bPlaylistFinishing = false;
	PendingOutroMoviePath.Reset();
	bPlaylistOutroRequested.store(false, std::memory_order_release);

	return OpenNextMovie();
}

void FBinkMovieStreamer::RequestPlaylistOutro(const FString& OutroMoviePath)
{
	if (OutroMoviePath.IsEmpty())
	{
		return;
	}

	// The path must be visible to the movie thread before the flag it gates on, so the release store below publishes both.
	PendingOutroMoviePath = OutroMoviePath;

	bPlaylistOutroRequested.store(true, std::memory_order_release);
}

FString FBinkMovieStreamer::GetMovieName()
{
	return StoredMoviePaths.IsValidIndex(MovieIndex) ? StoredMoviePaths[MovieIndex] : TEXT("");
}

bool FBinkMovieStreamer::IsLastMovieInPlaylist()
{
	return MovieIndex == StoredMoviePaths.Num() - 1;
}

void FBinkMovieStreamer::ForceCompletion()
{
	CloseMovie();
}

bool FBinkMovieStreamer::AdvanceAfterClipEnd()
{
	CloseMovie();

	// The outro was the clip that just ended, so the playlist is done rather than looping back into it.
	if (bPlaylistFinishing)
	{
		return true;
	}

	// Released at this boundary: append the caller's outro and play it once, in place of looping again.
	if (bPlaylistOutroRequested.load(std::memory_order_acquire))
	{
		bPlaylistFinishing = true;

		StoredMoviePaths.Add(PendingOutroMoviePath);
		// OpenNextMovie increments MovieIndex, so use Num() - 2 to open the appended outro at Num() - 1.
		MovieIndex = StoredMoviePaths.Num() - 2;
		OpenNextMovie();

		return false;
	}

	const int32 LastIndex = StoredMoviePaths.Num() - 1;

	if (MovieIndex < LastIndex)
	{
		OpenNextMovie();

		return false;
	}

	if (PlaybackType != MT_Normal)
	{
		MovieIndex = PlaybackType == MT_LoadingLoop ? StoredMoviePaths.Num() - 2 : -1;
		OpenNextMovie();

		return false;
	}

	return true;
}

bool FBinkMovieStreamer::Tick(FRHICommandListBase& RHICmdList, float DeltaTime)
{
	if (!bnk)
	{
		if (AdvanceAfterClipEnd())
		{
			return true;
		}
	}

	BINKHLINFO info = {};
	BinkHLGetInfo(bnk, &info);
	if (info.PlaybackState == 3)
	{
		if (AdvanceAfterClipEnd())
		{
			return true;
		}
	}
	if (!bnk)
	{
		return false;
	}

	// Decode the next frame for all playing Binks. During loading screens the game thread
	// DrawBinks path may not fire, so the streamer calls BinkHLProcess itself.
	{
		// Serialize against a concurrent game-thread BinkHLOpen that hasn't
		// registered its texture buffers yet (see GBinkHLProcessLock).
		FScopeLock HLLock(&GBinkHLProcessLock);
		BinkHLProcess();
	}

	FSlateTexture2DRHIRef* CurrentTexture = Texture.Get();
	if (CurrentTexture)
	{
		FVector2D destUpperLeft  = GetDefault<UBinkMoviePlayerSettings>()->BinkDestinationUpperLeft;
		FVector2D destLowerRight = GetDefault<UBinkMoviePlayerSettings>()->BinkDestinationLowerRight;

		if (!CurrentTexture->IsInitialized())
		{
			CurrentTexture->InitResource(RHICmdList);
		}

		FTextureRHIRef tex = CurrentTexture->GetTypedResource();
		uint32 binkw = tex.GetReference()->GetSizeX();
		uint32 binkh = tex.GetReference()->GetSizeY();
		bool is_hdr  = tex.GetReference()->GetFormat() != PF_B8G8R8A8;

		BINKHLINFO FrameInfo = {};
		BinkHLGetInfo(bnk, &FrameInfo);
		const bool bDecodedFrameReady = FrameInfo.TextureDrawFrame > 0 && FrameInfo.TextureDrawIndex < BINKMAXFRAMEBUFFERS;
		const bool bPublishFrame = bink_textures != nullptr && bDecodedFrameReady;
		if (bPublishFrame)
		{
			int32 tonemap, out_nits;
			BinkGetHDRSettings(tonemap, out_nits);

			// The movie streamer runs its own decode+draw loop (no DrawBinks involvement),
			// so draw directly here rather than queuing to PendingBinkTextureDraws.
			bink_textures->SetHDRSettings(tonemap, 1.0f, out_nits);
			bink_textures->SetDrawPosition(
				destUpperLeft.X, destUpperLeft.Y,
				destLowerRight.X, destLowerRight.Y);

			bink_textures->SetRenderTarget(tex.GetReference(), ERenderTargetLoadAction::EClear);

			bink_textures->Draw();
			MovieViewport->SetTexture(Texture);
		}

	}

	return false;
}

void FBinkMovieStreamer::Cleanup()
{
	FlushRenderingCommands();
	for (int32 TextureIndex = 0; TextureIndex < TextureFreeList.Num(); ++TextureIndex)
	{
		BeginReleaseResource(TextureFreeList[TextureIndex].Get());
	}
}

bool FBinkMovieStreamer::OpenNextMovie()
{
	MovieIndex++;
	check(StoredMoviePaths.Num() > 0 && MovieIndex < StoredMoviePaths.Num());

	UE_LOGF(LogBinkMoviePlayer, Log, "BinkOpenBegin clip=[%ls]", *GetMovieName());

	U32 bufferMode  = (U32)(int)GetDefault<UBinkMoviePlayerSettings>()->BinkBufferMode;
	U32 soundTrack  = (U32)(int)GetDefault<UBinkMoviePlayerSettings>()->BinkSoundTrack;
	U32 soundStart  = (U32)GetDefault<UBinkMoviePlayerSettings>()->BinkSoundTrackStart;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	FString MoviePathTbl[] =
	{
		StoredMoviePaths[MovieIndex] + TEXT(".bk2")
	};
	for (int i = 0; i < (int)(sizeof(MoviePathTbl) / sizeof(MoviePathTbl[0])) && !bnk; ++i)
	{
		FString FullMoviePath = BINKMOVIEPATH + MoviePathTbl[i];
#if PLATFORM_ANDROID
		if (!IAndroidPlatformFile::GetPlatformPhysical().FileExists(*FullMoviePath, /*bAllowAssets*/ true)) {
			continue;
		}

		FString MovieFilePath;
		int64 MovieFileOffset = 0;
		if (BinkGetAndroidMovieFile(FullMoviePath, MovieFilePath, MovieFileOffset))
		{
			bnk = BinkHLOpen(TCHAR_TO_UTF8(*MovieFilePath), soundTrack, soundStart, bufferMode, (U64)MovieFileOffset);
			if (!bnk)
			{
				UE_LOGF(LogBinkMoviePlayer, Warning, "FBinkMovieStreamer::OpenNextMovie: BinkHLOpen failed for %ls (%ls at offset %lld): %s", *FullMoviePath, *MovieFilePath, MovieFileOffset, BinkGetError());
			}
		}
#else
		if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*FullMoviePath)) 
		{
			FString AbsPath = PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*FullMoviePath);
			bnk = BinkHLOpen(TCHAR_TO_UTF8(*AbsPath), soundTrack, soundStart, bufferMode, 0);
		}
		if (!bnk) 
		{
			FString CookPath = *BinkUE4CookOnTheFlyPath(FPaths::ConvertRelativePathToFull(BINKMOVIEPATH), *MoviePathTbl[i]);
			if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*CookPath)) 
			{
				FString AbsPath = PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*CookPath);
				bnk = BinkHLOpen(TCHAR_TO_UTF8(*AbsPath), soundTrack, soundStart, bufferMode, 0);
			}
		}
#endif
	}

	// Only runs when the open above failed and a game set BinkMediaSetFilenameRetryOnFailure; with no callback the loop exits on its first check.
	for (int32 RetryIndex = 0; !bnk; ++RetryIndex)
	{
		const FString RetryPath = BinkGetRetryMoviePath(BINKMOVIEPATH + MoviePathTbl[0], RetryIndex);

		if (RetryPath.IsEmpty())
		{
			break;
		}

#if PLATFORM_ANDROID
		if (IAndroidPlatformFile::GetPlatformPhysical().FileExists(*RetryPath))
		{
			const int64 FileOffset = IAndroidPlatformFile::GetPlatformPhysical().FileStartOffset(*RetryPath);
			const FString FileRootPath = IAndroidPlatformFile::GetPlatformPhysical().FileRootPath(*RetryPath);
			bnk = BinkHLOpen(TCHAR_TO_UTF8(*FileRootPath), soundTrack, soundStart, bufferMode, (U64)FileOffset);
		}
#else
		if (PlatformFile.FileExists(*RetryPath))
		{
			bnk = BinkHLOpen(TCHAR_TO_UTF8(*PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*RetryPath)), soundTrack, soundStart, bufferMode, 0);
		}
#endif
	}

	if (!bnk)
	{
		return false;
	}

	const float Volume = FMath::Clamp(GetDefault<UBinkMoviePlayerSettings>()->BinkVolume, 0.0f, 1.0f);
	// Skipped at the default so titles that never set it keep Bink's own open volume.
	if (Volume != 1.0f)
	{
		BinkHLVolume(bnk, Volume);
	}

	// Create CPU-side decode buffers immediately. GPU textures created lazily on first Tick.
	bink_textures = FBinkTextures::CreateCPU(bnk, nullptr);

	if (!bink_textures)
	{
		UE_LOGF(LogBinkMoviePlayer, Error, "FBinkMovieStreamer::OpenNextMovie: Failed to create CPU decode buffers.");
		BinkCloseOnRenderThread(bnk, bink_textures);
		return false;
	}

	BINKHLINFO info = {};
	BinkHLGetInfo(bnk, &info);
	FIntPoint VideoDimensions = FIntPoint(info.Width, info.Height);

	if (VideoDimensions.X > 0 && VideoDimensions.Y > 0)
	{
		EPixelFormat pixelFmt = bink_force_pixel_format == PF_Unknown
			? (EPixelFormat)GetDefault<UBinkMoviePlayerSettings>()->BinkPixelFormat
			: bink_force_pixel_format;

		if (TextureFreeList.Num() > 0)
		{
			Texture = TextureFreeList.Pop();

			if (Texture->GetWidth() != VideoDimensions.X || Texture->GetHeight() != VideoDimensions.Y)
			{
				FSlateTexture2DRHIRef* ref = Texture.Get();
				ENQUEUE_RENDER_COMMAND(UpdateMovieTexture)([ref, VideoDimensions](FRHICommandListImmediate& RHICmdList)
				{
					ref->Resize(VideoDimensions.X, VideoDimensions.Y);
				});
			}
		}
		else
		{
			const bool bCreateEmptyTexture = true;
			Texture = MakeShareable(new FSlateTexture2DRHIRef(VideoDimensions.X, VideoDimensions.Y, pixelFmt, NULL, TexCreate_RenderTargetable, bCreateEmptyTexture));
			FSlateTexture2DRHIRef* ref = Texture.Get();

			ENQUEUE_RENDER_COMMAND(InitMovieTexture)([ref](FRHICommandListImmediate& RHICmdList)
			{
				ref->InitResource(RHICmdList);
			});
		}
	}
	return true;
}

void FBinkMovieStreamer::CloseMovie()
{
	if (bnk)
	{
		UE_LOGF(LogBinkMoviePlayer, Log, "BinkCloseBegin clip=[%ls]", *GetMovieName());
	}

	if (GetMoviePlayer() != nullptr)
	{
		BroadcastCurrentMovieClipFinished(GetMovieName());
	}

	if (Texture.IsValid())
	{
		TextureFreeList.Add(Texture);
		MovieViewport->SetTexture(NULL);
		Texture.Reset();
	}

	if (bnk)
	{
		BinkCloseOnRenderThread(bnk, bink_textures);
	}
}
