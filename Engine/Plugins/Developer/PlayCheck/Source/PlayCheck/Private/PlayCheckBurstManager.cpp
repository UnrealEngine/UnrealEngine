// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckBurstManager.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckFrameRows.h"
#include "PlayCheckFrameSource.h"
#include "PlayCheckGlyphAtlas.h"
#include "PlayCheckInputBurnIn.h"
#include "PlayCheckInputDisplay.h"
#include "PlayCheckInputManifest.h"
#include "PlayCheckMp4Decoder.h"
#include "PlayCheckMp4Encoder.h"
#include "PlayCheckRealtimeRecorder.h"
#include "PlayCheckModule.h"
#include "PlayCheckOverlayRegistry.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckReadbackRing.h"
#include "PlayCheckRenderModes.h"
#include "PlayCheckSessionControl.h"
#include "PlayCheckSoftwareVideoSink.h"
#include "PlayCheckViewportSizing.h"
#include "PlayCheckWindowFrameReader.h"
#include "PlayCheckLightingSettle.h"

#include <atomic>
#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Tasks/Task.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopedSlowTask.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Math/UnrealMathUtility.h"
#include "Modules/ModuleManager.h"
#include "IImageWrapperModule.h"
#include "IImageWrapper.h"
#include "ImageCore.h"
#include "HAL/IConsoleManager.h"
#include "Application/ThrottleManager.h"
#include "UObject/Package.h"
#if WITH_EDITOR
#include "Editor.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#endif

#include "UnrealClient.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "RHIGlobals.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/EngineCustomTimeStep.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
// The staged camera's own accessors. This is the one direction the dependency runs: the capture
// reads the director, never the other way round, so a project that stages no camera still
// captures exactly as it did before and simply carries the sentinels.
#include "PlayCheckCameraDirectorSubsystem.h"
#include "PlayCheckSceneSnapshot.h"
// The world clock stamped onto every captured frame. FObjectTrace is declared only under
// OBJECT_TRACE_ENABLED, which ObjectTrace.h pulls in via ObjectTraceDefines.h.
#include "ObjectTrace.h"

// Every run lands under <Project>/Saved/Capture/. Named once here rather than spelled at each use so
// the layout cannot drift between the run directory and the compose directory.
static const TCHAR* const CaptureRootDirName = TEXT("Capture");

// The run's mp4 encode, launched by LaunchMp4Encode and polled by the EncodingMp4 branch. The task
// captures only values, so it references nothing the game thread can free; the cancel flag is shared
// with it, and every exit from EncodingMp4 either collects the finished task or sets the flag and
// waits before this goes.
struct FPlayCheckMp4EncodeInFlight
{
	UE::Tasks::TTask<FPlayCheckMp4EncodeOutcome> Task;
	TSharedRef<std::atomic<bool>> bCancelRequested = MakeShared<std::atomic<bool>>(false);
	FString Mp4Path;
	int32 FrameCount = 0;
};

namespace PlayCheckTimecodeFont
{
	// What one stamp pass could not draw, accumulated across the pass and reported once at its end.
	struct FGlyphMissReport
	{
		int32 UnrenderableCharacterCount = 0;
		TSet<TCHAR> UnrenderableCharacters;
		FString FirstOffendingText;
	};
}

// The process's anti-aliased glyphs in the stamp font's cell metrics, so every derived size and layout is unchanged;
// null where nothing can render, which keeps the 5x7 font. Game thread only.
static TSharedPtr<const FPlayCheckGlyphAtlas> GetStampGlyphAtlas()
{
	return FPlayCheckGlyphAtlas::GetOrBuild(PlayCheckTimecodeFont::GlyphWidth + 1, PlayCheckTimecodeFont::GlyphHeight + 3);
}

// One frame's share of the stamp pass: the frame on disk, the lines to burn into it, formatted on the game
// thread from the run's recorded samples so the workers read nothing the run owns, and the burned-in Deck
// image it carries (INDEX_NONE for none).
struct FPlayCheckFrameStamp
{
	FString FramePath;
	TArray<FString> Lines;
	int32 DeckImageIndex = INDEX_NONE;
};

// The Deck images a stamp pass composites, with where they sit: placed per frame from its own size, by the
// rule the live overlay follows.
struct FPlayCheckStampDeck
{
	TSharedPtr<const TArray<FPlayCheckDeckImage>> Images;
	EPlayCheckDeckAnchor Anchor = EPlayCheckDeckAnchor::BottomLeft;
	FVector2f Offset = FVector2f::ZeroVector;
};

struct FPlayCheckStampPassOutcome
{
	int32 StampedCount = 0;
	double Seconds = 0.0;
	PlayCheckTimecodeFont::FGlyphMissReport GlyphMisses;
};

// The run's stamp pass, launched by LaunchStampPass and polled by the ComposingSheets branch. Like the
// mp4 encode, the task captures only values.
struct FPlayCheckStampPassInFlight
{
	UE::Tasks::TTask<FPlayCheckStampPassOutcome> Task;
	int32 FrameCount = 0;
	// The pass burns the Deck into the frames.
	bool bCarriesDeck = false;
};

// The pipeline client's input burn-in: every saved frame's view state, de-duplicated, rendered on the game
// thread a batch per tick. The renderer goes once every image is read back.
struct FPlayCheckInputBurnInInFlight
{
	TUniquePtr<FPlayCheckDeckRenderer> Renderer;
	TArray<FPlayCheckDeckViewState> DistinctStates;
	TMap<uint32, TArray<int32>> DistinctStatesByHash;
	TArray<FPlayCheckDeckImage> Images;
	// Each saved frame's index into DistinctStates, by clean filename; a frame with no engine clock has no entry.
	TMap<FString, int32> ImageIndexByFilename;
	FPlayCheckStampDeck StampDeck;
	TArray<FString> UsedInputNames;
	// Each burned control's label, with the key captions it shows over the capture.
	TArray<FString> BurnedControls;
	int32 RecordedInputCount = 0;
	int32 FrameCount = 0;
	double StartSeconds = 0.0;
};

// The run's contact-sheet compose, launched by LaunchSheetCompose and polled by the ComposingSheets
// branch. Unlike the two tasks above it runs the manager's own composer, so it reads and writes the
// run's members: the frames and samples it reads are fixed once the run is in ComposingSheets, and the
// sheet records it writes are read only after it is collected. Every exit from ComposingSheets
// collects it or waits for it first, and the manager's destructor checks that nothing is in flight.
struct FPlayCheckSheetComposeInFlight
{
	UE::Tasks::TTask<bool> Task;
	double StartSeconds = 0.0;
};

// A client's stills being written from its mp4, launched by LaunchMp4Stills and polled by the ComposingSheets branch
// ahead of the compose. The task holds values only and touches nothing of the run: the game thread applies its outcome
// when it collects it. The cancel flag stops it before its next frame, and before it opens the mp4 when it has not
// started. Wait() can run a task that has not started on the waiting thread, where Media Foundation must not decode:
// set the flag before waiting.
struct FPlayCheckMp4StillsInFlight
{
	UE::Tasks::TTask<FPlayCheckMp4StillsOutcome> Task;
	TSharedRef<std::atomic<bool>> bCancelRequested = MakeShared<std::atomic<bool>>(false);
	FString Mp4Path;
	// Each still's PNG, in the order of the client's Mp4Stills as the task was launched.
	TArray<FString> Paths;
};

// The frame PNGs a finished run does not keep, being deleted on a worker before its result is published.
struct FPlayCheckFrameDeleteInFlight
{
	UE::Tasks::FTask Task;
	FPlayCheckBurstResult Result;
	EPlayCheckBurstState FinalState = EPlayCheckBurstState::Completed;
};

namespace PlayCheckBurstManagerPrivate
{
	// Quiet: a path with no file is not an error here.
	int32 DeleteFiles(const TArray<FString>& Paths)
	{
		int32 DeletedCount = 0;
		for (const FString& Path : Paths)
		{
			DeletedCount += IFileManager::Get().Delete(*Path, /*RequireExists=*/true, /*EvenReadOnly=*/false, /*Quiet=*/true) ? 1 : 0;
		}
		return DeletedCount;
	}
}

// The top-level stage of a run filming several players, launched by LaunchCrossClientStage once every client's
// own passes are done and polled by the EncodingMp4 branch. Like the mp4 encode, the task captures only values,
// and its cancel flag stops the combined.mp4 encode before its next frame.
struct FPlayCheckCrossClientInFlight
{
	UE::Tasks::TTask<FPlayCheckCrossClientRecord> Task;
	TSharedRef<std::atomic<bool>> bCancelRequested = MakeShared<std::atomic<bool>>(false);
	double StartSeconds = 0.0;
};

// The frame-rate limits lifted while a run films. A positive t.MaxFPS is returned by
// UEngine::GetMaxTickRate in place of the smoothed rate (and, in -game, of a listen server's tick-rate
// clamp), and UEditorEngine::GetMaxTickRate returns it ahead of the editor's 120 Hz clamp and its 60 Hz
// cap on battery, so one cap far above any achievable rate lifts all of them. VSync is lifted in the game
// and in the editor's own windows. A project's bUseFixedFrameRate and t.IdleWhenNotForeground are left
// as it chose.
struct FPlayCheckFrameLimitCVar
{
	const TCHAR* Name;
	const TCHAR* Value;
};
static constexpr FPlayCheckFrameLimitCVar PlayCheckFrameLimitCVars[] =
{
	{ TEXT("t.MaxFPS"), TEXT("10000") },
	{ TEXT("r.VSync"), TEXT("0") },
	{ TEXT("r.VSyncEditor"), TEXT("0") },
};
static_assert(UE_ARRAY_COUNT(PlayCheckFrameLimitCVars) <= 32, "the frame-limit masks hold one bit per frame-limit cvar");

// Each stamp worker holds a decoded frame and its re-encoded copy at once, about 70 MB at 4K, so the
// pass is spread over about this many workers rather than all of them (ParallelFor's minimum batch
// size bounds its worker count; a thread waiting on the pass can join in as one more).
static constexpr int32 MaxStampPassWorkers = 8;

// Whether a PNG header's size can be decoded into one TArray<FColor>: positive, and few enough pixels
// that the int32 element count and its byte size both fit. A corrupt or oversized file on disk, a
// reloaded manifest's included, would otherwise wrap the product and size the buffer wrong.
static bool IsUsablePlayCheckPngSize(const int64 Width, const int64 Height)
{
	return Width > 0 && Height > 0 && Width * Height <= MAX_int32 / 4;
}

// Decode one frame PNG to top-down 8-bit BGRA. Safe off the game thread given a module reference
// obtained on it. False, with the path and the failing step in OutError, when the file cannot be read.
static bool DecodePlayCheckPngToBgra(IImageWrapperModule& ImageWrapperModule, const FString& PngPath,
	TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)
{
	TArray<uint8> RawFileData;
	if (!FFileHelper::LoadFileToArray(RawFileData, *PngPath))
	{
		OutError = FString::Printf(TEXT("could not read %s"), *PngPath);
		return false;
	}
	const TSharedPtr<IImageWrapper> Reader = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
	check(Reader.IsValid());
	if (!Reader->SetCompressed(RawFileData.GetData(), RawFileData.Num()))
	{
		OutError = FString::Printf(TEXT("%s is not a readable PNG"), *PngPath);
		return false;
	}
	if (!IsUsablePlayCheckPngSize(Reader->GetWidth(), Reader->GetHeight()))
	{
		OutError = FString::Printf(TEXT("%s has an unusable size %lldx%lld"), *PngPath, Reader->GetWidth(), Reader->GetHeight());
		return false;
	}
	OutWidth = static_cast<int32>(Reader->GetWidth());
	OutHeight = static_cast<int32>(Reader->GetHeight());
	OutPixels.SetNumUninitialized(OutWidth * OutHeight);
	if (!Reader->GetRaw(ERGBFormat::BGRA, 8,
			TArrayView64<uint8>(reinterpret_cast<uint8*>(OutPixels.GetData()), static_cast<int64>(OutPixels.Num()) * 4)))
	{
		OutError = FString::Printf(TEXT("could not decode the pixels of %s"), *PngPath);
		return false;
	}
	return true;
}

// A frame for the composer, as top-down 8-bit BGRA: FilmedClient's PNG Filename, or with Mp4Frames, the open mp4 of a
// run whose frames are only there, the mp4 frame that row names. Mp4Frames is read on the thread that opened it.
static bool LoadPlayCheckComposeFrame(IImageWrapperModule& ImageWrapperModule, IPlayCheckFrameSource* const Mp4Frames,
	const FPlayCheckFilmedClient& FilmedClient, const FString& Filename, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)
{
	if (Mp4Frames == nullptr)
	{
		return DecodePlayCheckPngToBgra(ImageWrapperModule, FilmedClient.OutputDirectory / Filename, OutPixels, OutWidth, OutHeight, OutError);
	}
	const int32* const Mp4Frame = FilmedClient.RecorderMp4FrameByFilename.Find(Filename);
	if (Mp4Frame == nullptr)
	{
		OutError = FString::Printf(TEXT("%s names no frame of %s"), *Filename, *FilmedClient.RealtimeMp4Path);
		return false;
	}
	if (!Mp4Frames->ReadFrame(*Mp4Frame, OutPixels, OutError))
	{
		OutError = FString::Printf(TEXT("frame %d of %s (%s): %s"), *Mp4Frame, *FilmedClient.RealtimeMp4Path, *Filename, *OutError);
		return false;
	}
	OutWidth = Mp4Frames->GetFrameSize().X;
	OutHeight = Mp4Frames->GetFrameSize().Y;
	return true;
}

// The GOP handed to the H.264 encoder -- for a run's own mp4 and for Compose -- and the number written
// into manifest.json's mp4_keyframe_interval_frames. One constant rather than several literals, so
// the interval a reader is told cannot drift from the interval the encoder was given.
//
// Without it, an encoder's default GOP can leave a three-second clip a single IDR at frame 0, and an
// agent seeking that mp4 decodes from the head of the file on every probe. At ten, the worst case
// from any seek point is nine predicted frames of decode. File size is an accepted cost; an agent's
// review time, not bytes, is what this spends.
static constexpr int32 PlayCheckMp4KeyframeIntervalFrames = 10;

static TAutoConsoleVariable<int32> CVarPlayCheckStillsFromMp4(
	TEXT("capture.StillsFromMp4"),
	0,
	TEXT("1: a Realtime capture with stills=auto samples no still while it records and writes its stills from the finished mp4 instead, one per sample_every mp4 frames. Those stills are decoded H.264 4:2:0: close to the frames filmed, not equal to them. Read when a capture begins. Default 0."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarPlayCheckGpuRecorder(
	TEXT("capture.GpuRecorder"),
	0,
	TEXT("1: a Fixed or Dilation capture sends each frame to the recorder Realtime uses as it is drawn (hardware H.264, or software without one) instead of writing a PNG per frame and encoding them afterwards. The mp4 holds every frame at its exact time and waits up to 1 s for a busy encoder rather than dropping; stills=auto keeps an exact PNG of every sample_every-th frame; sheets come from the mp4; neither the mp4 nor the PNGs carry a burned-in stamp. Read when a capture begins. Default 0."),
	ECVF_Default);

static const TCHAR* GetPlayCheckStillsName(const EPlayCheckBurstStills Stills)
{
	switch (Stills)
	{
	case EPlayCheckBurstStills::Sheets: return TEXT("sheets");
	case EPlayCheckBurstStills::None: return TEXT("none");
	default: return TEXT("auto");
	}
}

// Whether a recorder run's frame n is shown at exactly n / fps: Fixed, or any run that asked for a playback rate. A
// Dilation run that asked for none shows each frame when it was drawn.
static bool IsPlayCheckRecorderEvenlyTimed(const FPlayCheckBurstOptions& Options)
{
	return Options.bFixedTimestep || Options.PlaybackFpsRequested > 0;
}

// The overview's stride convention, shared with the cross-client grid: TileCount indices into ItemCount
// items, at a stride rounded UP (rounding down left the tail of a run off the root node entirely), clamped,
// cut short where a clamp would repeat an index, and the last one anchored on the last item. The indices are
// RETURNED and published, never left to be replayed as first + k * stride: the anchored last one is not.
static TArray<int32> ChoosePlayCheckStridedIndices(const int32 ItemCount, const int32 TileCount, int32& OutStride)
{
	check(ItemCount > 0 && TileCount > 0);
	const int32 ClampedTileCount = FMath::Min(TileCount, ItemCount);
	OutStride = FMath::Max(1, FMath::DivideAndRoundUp(ItemCount, ClampedTileCount));
	TArray<int32> Indices;
	Indices.Reserve(ClampedTileCount);
	for (int32 TileIndex = 0; TileIndex < ClampedTileCount; ++TileIndex)
	{
		const int32 ItemIndex = FMath::Min(TileIndex * OutStride, ItemCount - 1);
		// A duplicate index makes the list non-monotonic, and a reader bisecting it would land anywhere.
		if (Indices.Num() > 0 && ItemIndex <= Indices.Last())
		{
			break;
		}
		Indices.Add(ItemIndex);
	}
	if (Indices.Num() >= 2 && Indices.Last() != ItemCount - 1)
	{
		Indices.Last() = ItemCount - 1;
	}
	return Indices;
}

// The cross-client outputs of a run filming several players, fixed literals under its run directory.
static const TCHAR* const PlayCheckCrossClientGridFilename = TEXT("cross_client_grid.png");
static const TCHAR* const PlayCheckCombinedMp4Filename = TEXT("combined.mp4");

// A Realtime client's per-frame index of its mp4, beside its manifest.json.
static const TCHAR* const PlayCheckMp4FramesFilename = TEXT("mp4_frames.jsonl");

// manifest.json's frame_source and the results' FrameSource: the viewport's own render, or the viewport as shown.
static const TCHAR* const PlayCheckFrameSourceRenderTarget = TEXT("render_target");
static const TCHAR* const PlayCheckFrameSourceOnScreen = TEXT("on_screen");

// A viewport filmed at its own size (bShowUI, Resolution 0,0, a -game window) films small when it is small, so Begin
// warns about one smaller than this in either dimension.
static constexpr int32 SmallViewportWarningWidth = 1280;
static constexpr int32 SmallViewportWarningHeight = 720;

// A viewport whose render size Begin changed starts with temporal history (TSR, Lumen, auto-exposure) from the old size,
// so at least this many warm-up frames are discarded before the clip starts.
static constexpr int32 MinWarmupFramesAfterResize = 8;

// How long FlushingFrames waits with no frame arriving before it gives up on the rest. A request is
// serviced by the next draw, so a live one lands within a tick or two; both limits must pass, so a
// slow frame rate cannot trip the seconds and a hitch cannot trip the ticks.
static constexpr int32 FlushStallTicks = 60;
static constexpr double FlushStallSeconds = 5.0;

// The characters a tag or label may not carry: '%' would be consumed as a format specifier by the
// FString::Printf path builders (BuildFrameFilename), and the rest are illegal in Windows filenames.
static const TCHAR* const PlayCheckInvalidTagCharacters = TEXT("%<>:\"/\\|?*");

static bool ContainsPlayCheckInvalidTagCharacter(const FString& Text)
{
	for (const TCHAR* InvalidCharacter = PlayCheckInvalidTagCharacters; *InvalidCharacter != TEXT('\0'); ++InvalidCharacter)
	{
		int32 FoundIndex = INDEX_NONE;
		if (Text.FindChar(*InvalidCharacter, FoundIndex))
		{
			return true;
		}
	}
	return false;
}

// A world as a log line or a manifest names it: by its package, which carries the PIE instance
// (UEDPIE_0_<Map>, UEDPIE_1_<Map>), where every client's world has the map's own name.
static FString DescribeWorld(const UWorld* const World)
{
	return World != nullptr ? World->GetOutermost()->GetName() : FString(TEXT("none"));
}

// One time_dilation record as manifest.json publishes it. found_at_begin, applied and restore describe the
// slowed world, the authority; the observed range, held_for_whole_run and the tick count describe the filmed
// one. One world on a standalone, listen-server or -game capture, two on a network client's.
struct FPlayCheckTimeDilationRecord
{
	bool bSetByCapture = false;
	float FoundAtBegin = 1.0f;
	float Applied = 1.0f;
	float ObservedMin = 1.0f;
	float ObservedMax = 1.0f;
	bool bHeldForWholeRun = true;
	int32 FilmingTicksOffExpected = 0;
	// Unset at the top of a multi_client manifest, whose frames are of several worlds.
	TOptional<FString> FilmedWorld;
	FString SlowedWorld;
	FString Restore;
};

static TSharedRef<FJsonValueObject> MakeTimeDilationRecordJson(const FPlayCheckTimeDilationRecord& Record)
{
	const TSharedRef<FJsonObject> TimeDilationObj = MakeShared<FJsonObject>();
	TimeDilationObj->SetBoolField(TEXT("set_by_capture"), Record.bSetByCapture);
	TimeDilationObj->SetNumberField(TEXT("found_at_begin"), Record.FoundAtBegin);
	if (Record.bSetByCapture)
	{
		TimeDilationObj->SetNumberField(TEXT("applied"), Record.Applied);
	}
	else
	{
		TimeDilationObj->SetField(TEXT("applied"), MakeShared<FJsonValueNull>());
	}
	TimeDilationObj->SetNumberField(TEXT("observed_min"), Record.ObservedMin);
	TimeDilationObj->SetNumberField(TEXT("observed_max"), Record.ObservedMax);
	TimeDilationObj->SetBoolField(TEXT("held_for_whole_run"), Record.bHeldForWholeRun);
	TimeDilationObj->SetNumberField(TEXT("filming_ticks_off_expected"), Record.FilmingTicksOffExpected);
	if (Record.FilmedWorld.IsSet())
	{
		TimeDilationObj->SetStringField(TEXT("filmed_world"), Record.FilmedWorld.GetValue());
	}
	else
	{
		TimeDilationObj->SetField(TEXT("filmed_world"), MakeShared<FJsonValueNull>());
	}
	TimeDilationObj->SetStringField(TEXT("slowed_world"), Record.SlowedWorld);
	TimeDilationObj->SetStringField(TEXT("restore"), Record.Restore);
	return MakeShared<FJsonValueObject>(TimeDilationObj);
}

// A size as manifest.json publishes it: [w, h], or null when it is unset or zero.
static TSharedRef<FJsonValue> MakeSizeJson(const TOptional<FIntPoint>& Size)
{
	if (!Size.IsSet() || Size.GetValue() == FIntPoint::ZeroValue)
	{
		return MakeShared<FJsonValueNull>();
	}
	TArray<TSharedPtr<FJsonValue>> SizeArray;
	SizeArray.Add(MakeShared<FJsonValueNumber>(Size.GetValue().X));
	SizeArray.Add(MakeShared<FJsonValueNumber>(Size.GetValue().Y));
	return MakeShared<FJsonValueArray>(SizeArray);
}

// A string a manifest publishes as null when it is empty.
static TSharedRef<FJsonValue> MakeStringOrNullJson(const FString& Text)
{
	return Text.IsEmpty() ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueString>(Text));
}

// A manifest's missing_frame_reasons: the lost frames counted by reason token, an empty object when none was lost.
static TSharedRef<FJsonObject> MakeLostFrameReasonsJson(const TMap<FString, int32>& LostFrameReasons)
{
	const TSharedRef<FJsonObject> ReasonsObj = MakeShared<FJsonObject>();
	for (const TPair<FString, int32>& Lost : LostFrameReasons)
	{
		ReasonsObj->SetNumberField(Lost.Key, Lost.Value);
	}
	return ReasonsObj;
}

// A size a manifest published with MakeSizeJson, read back; unset when it is absent, null or malformed.
static TOptional<FIntPoint> ReadSizeJson(const FJsonObject& Object, const TCHAR* const FieldName)
{
	const TArray<TSharedPtr<FJsonValue>>* SizeArray = nullptr;
	double Width = 0.0;
	double Height = 0.0;
	if (!Object.TryGetArrayField(FieldName, SizeArray) || SizeArray->Num() != 2
		|| !(*SizeArray)[0]->TryGetNumber(Width) || !(*SizeArray)[1]->TryGetNumber(Height))
	{
		return {};
	}
	return FIntPoint(FMath::RoundToInt32(Width), FMath::RoundToInt32(Height));
}

// filmed_player, and the player half of a multi_client manifest's clients[] entry: who a client's frames are
// of, as its last delivered frame showed it.
static TSharedRef<FJsonObject> MakeFilmedPlayerJson(const FPlayCheckFilmedClient& FilmedClient)
{
	const TSharedRef<FJsonObject> FilmedPlayerObj = MakeShared<FJsonObject>();
	FilmedPlayerObj->SetNumberField(TEXT("number"), FilmedClient.Player.Number);
	FilmedPlayerObj->SetStringField(TEXT("role"), UE::PlayCheck::GetPlayerRoleName(FilmedClient.Player.Role));
	FilmedPlayerObj->SetStringField(TEXT("world"), FilmedClient.PlayerRef.World);
	FilmedPlayerObj->SetStringField(TEXT("controller"), FilmedClient.PlayerRef.Controller);
	FilmedPlayerObj->SetStringField(TEXT("pawn"), FilmedClient.PlayerRef.Pawn);
	FilmedPlayerObj->SetStringField(TEXT("render_mode"), UE::PlayCheck::GetRenderModeName(FilmedClient.Player.RenderMode));
	TArray<TSharedPtr<FJsonValue>> ViewportSizeArray;
	ViewportSizeArray.Add(MakeShared<FJsonValueNumber>(FilmedClient.ViewportSize.X));
	ViewportSizeArray.Add(MakeShared<FJsonValueNumber>(FilmedClient.ViewportSize.Y));
	FilmedPlayerObj->SetArrayField(TEXT("viewport_size"), ViewportSizeArray);
	return FilmedPlayerObj;
}

// other_players: each player as {number, role}.
static TArray<TSharedPtr<FJsonValue>> MakeOtherPlayersJson(const TArray<FPlayCheckPlayer>& OtherPlayers)
{
	TArray<TSharedPtr<FJsonValue>> OtherPlayersArray;
	for (const FPlayCheckPlayer& Player : OtherPlayers)
	{
		const TSharedRef<FJsonObject> OtherPlayerObj = MakeShared<FJsonObject>();
		OtherPlayerObj->SetNumberField(TEXT("number"), Player.Number);
		OtherPlayerObj->SetStringField(TEXT("role"), UE::PlayCheck::GetPlayerRoleName(Player.Role));
		OtherPlayersArray.Add(MakeShared<FJsonValueObject>(OtherPlayerObj));
	}
	return OtherPlayersArray;
}

// frame_limits_held: each frame-rate limit the console held above the capture's own, as "name=value"; empty when none was.
static TArray<TSharedPtr<FJsonValue>> MakeFrameLimitsHeldJson(const TArray<FString>& FrameLimitsHeld)
{
	TArray<TSharedPtr<FJsonValue>> HeldArray;
	for (const FString& Held : FrameLimitsHeld)
	{
		HeldArray.Add(MakeShared<FJsonValueString>(Held));
	}
	return HeldArray;
}

// Out-of-line so the public header can forward-declare FPlayCheckRealtimeRecorder rather than pull the
// AVCodecs encoder headers into every consumer. TUniquePtr's deleter needs the complete type, which
// it has here via PlayCheckRealtimeRecorder.h.
FPlayCheckBurstManager::FPlayCheckBurstManager()
{
	// Its own tag per manager: an Unset removes every entry under a tag, so a shared one would let one
	// manager's restore lift another's override.
	static std::atomic<int32> NextThrottleCVarTagNumber = 1;
	ThrottleCVarTag = FName(TEXT("PlayCheck"), NextThrottleCVarTagNumber++);
	ViewportRenderedCaptureHandle = UGameViewportClient::OnViewportRendered().AddRaw(
		this, &FPlayCheckBurstManager::OnViewportRenderedCaptureFrame);
	ShotEndedHandle = UPlayCheckCameraDirectorSubsystem::OnShotEnded().AddRaw(this, &FPlayCheckBurstManager::OnCameraShotEnded);
}

FPlayCheckBurstManager::~FPlayCheckBurstManager()
{
	// Module shutdown aborts the active run, and with it any compose, stamp pass or encode, before the
	// manager goes.
	check(!Mp4Encode.IsValid());
	check(!StampPass.IsValid());
	check(!SheetCompose.IsValid());
	check(!Mp4StillsWrite.IsValid());
	check(!CrossClientStage.IsValid());
	check(!FrameDelete.IsValid());
	UGameViewportClient::OnViewportRendered().Remove(ViewportRenderedCaptureHandle);
	UPlayCheckCameraDirectorSubsystem::OnShotEnded().Remove(ShotEndedHandle);
	// A run shutdown could not end (listeners kept starting captures) is still listening.
	EndLightingSettle();
}

FPlayCheckFilmedClient::FPlayCheckFilmedClient() = default;
FPlayCheckFilmedClient::~FPlayCheckFilmedClient() = default;
FPlayCheckFilmedClient::FPlayCheckFilmedClient(FPlayCheckFilmedClient&&) = default;
FPlayCheckFilmedClient& FPlayCheckFilmedClient::operator=(FPlayCheckFilmedClient&&) = default;

FPlayCheckFilmedClient& FPlayCheckBurstManager::PipelineClient()
{
	check(FilmedClients.IsValidIndex(PipelineClientIndex));
	return FilmedClients[PipelineClientIndex];
}

const FPlayCheckFilmedClient& FPlayCheckBurstManager::PipelineClient() const
{
	check(FilmedClients.IsValidIndex(PipelineClientIndex));
	return FilmedClients[PipelineClientIndex];
}

FString FPlayCheckBurstManager::ResolveTimingModeName(const FPlayCheckBurstOptions& Options)
{
	// Begin() check()s that realtime and fixed timestep are never both set, so the order of these
	// two tests cannot hide a combination.
	if (Options.bRealtime)
	{
		return TEXT("realtime");
	}
	return Options.bFixedTimestep ? TEXT("fixed") : TEXT("dilation");
}

static_assert(FPlayCheckBurstOptions::MaxResolutionX == FPlayCheckMp4Encoder::MaxEncodedWidth
	&& FPlayCheckBurstOptions::MaxResolutionY == FPlayCheckMp4Encoder::MaxEncodedHeight,
	"The largest Resolution must be the largest frame the hardware encoder takes");

TOptional<FIntPoint> FPlayCheckBurstOptions::GetWantedViewportSize() const
{
	if (bShowUI)
	{
		return {};
	}
	if (!Resolution.IsSet())
	{
		return FIntPoint(DefaultResolutionX, DefaultResolutionY);
	}
	if (Resolution.GetValue() == FIntPoint::ZeroValue)
	{
		return {};
	}
	return Resolution.GetValue();
}

void FPlayCheckBurstManager::SuppressScreenMessagesForDueFrame()
{
	// As FScreenshotRequest::RequestScreenshot does for a screenshot without UI: on-screen debug messages
	// are drawn into the viewport's own canvas, so a show-UI-off frame read back with them on would carry
	// them. Recorded once per due frame and handed back once every due frame has been drawn, or on the next filming tick; a
	// render-target Realtime run, whose every frame is read from that canvas's target, holds it from Begin to its end.
	if (bScreenMessagesSuppressed)
	{
		return;
	}
	bScreenMessagesPriorState = GAreScreenMessagesEnabled;
	GAreScreenMessagesEnabled = false;
	bScreenMessagesSuppressed = true;
}

void FPlayCheckBurstManager::RestoreScreenMessagesIfSuppressed()
{
	if (!bScreenMessagesSuppressed)
	{
		return;
	}
	GAreScreenMessagesEnabled = bScreenMessagesPriorState;
	bScreenMessagesSuppressed = false;
}

// The readings a frame's manifest row takes from its filmed world. Call it where that engine frame's world state is
// final and its pixels show it: the draw on the screenshot path, the burst manager's tick on the realtime path.
// OutViewingController is the controller the camera was (or would have been) read through, for the caller's log.
FPlayCheckFrameReadings UE::PlayCheck::ReadFrameReadings(UWorld* const World, APlayerController*& OutViewingController)
{
	FPlayCheckFrameReadings Readings;
	OutViewingController = nullptr;
	// The world clock. GetWorldElapsedTime returns the identical double the Animation trace stamps as
	// RecordingTime on every message, which is what lets a contact-sheet tile and a trace row be joined.
	// -1.0 / -1 are explicit "no clock available" sentinels so a reader can tell that from "frame not
	// written by this path". The tick counter is uint16 engine-side and wraps every 65536 ticks, so the
	// elapsed time is the primary key and the counter is corroboration; engine_frame is the wide,
	// script-joinable key.
#if OBJECT_TRACE_ENABLED
	if (World != nullptr)
	{
		// Passing the world as the object is correct: UWorld::GetWorld() returns itself.
		Readings.WorldElapsedTime = FObjectTrace::GetWorldElapsedTime(World);
		Readings.WorldTickCounter = static_cast<int32>(FObjectTrace::GetObjectWorldTickCounter(World));
	}
#endif
	// PlayCheck's own clocks: the engine frame a script's get_frame_count() names (the world tick that ran in
	// this engine frame is the state the pixels show), and the world's game time on the get_time_seconds
	// epoch. Neither wraps nor resets. Every filmed client is drawn inside the same engine frame, so
	// engine_frame joins their rows by construction.
	Readings.EngineClock.EngineFrame = static_cast<int64>(GFrameCounter);
	Readings.EngineClock.WorldTimeSeconds = World != nullptr ? World->GetTimeSeconds() : -1.0;
	if (World == nullptr)
	{
		return Readings;
	}

	// The lens the pixels were rendered through -- not the lens of the tick that asked for them. ABSOLUTE values
	// only: the per-captured-frame step is derived in the manifest writer's sorted loop.
	//
	// The controller is resolved now, not taken from Begin: a player repossessed or given a new controller
	// mid-run is filmed through the new one, and the manifest names the controller and pawn of the last frame
	// it delivers.
	OutViewingController = UE::PlayCheckScene::FindViewingPlayerController(*World);
	if (OutViewingController == nullptr || OutViewingController->PlayerCameraManager == nullptr)
	{
		return Readings;
	}
	// A staged shot draws the viewport from its camera while the camera manager stays on the player's, so the staged view
	// is the lens. Otherwise the camera manager's own cache view, never the rig component: a project camera component
	// writes its mode-stack result back onto its own transform every frame, so a component read returns last frame's
	// output. The qualified call reads the engine cache directly; a project override may restrict who can call it.
	const UPlayCheckCameraDirectorSubsystem* const CameraDirector = World->GetSubsystem<UPlayCheckCameraDirectorSubsystem>();
	FMinimalViewInfo DrawnView;
	if (CameraDirector == nullptr || CameraDirector->GetStagedCameraFor(*OutViewingController) == nullptr || !CameraDirector->TryReadStagedView(DrawnView))
	{
		DrawnView = OutViewingController->PlayerCameraManager->APlayerCameraManager::GetCameraCacheView();
	}
	FPlayCheckFrameCameraSample& CameraSample = Readings.Camera.Emplace();
	CameraSample.Location = DrawnView.Location;
	CameraSample.Rotation = DrawnView.Rotation;
	CameraSample.FieldOfViewDegrees = DrawnView.FOV;
	// The subject half comes from the director's public accessors, recomputed fresh against this same lens.
	// Its absence is not an error: a capture with no staged shot has a lens but no subject, and the sentinels
	// say exactly that.
	if (CameraDirector != nullptr)
	{
		CameraDirector->GetActiveSubjectTelemetry(CameraSample.SubjectId, CameraSample.SubjectDistanceUu, CameraSample.SubjectBearingDegrees);
	}
	return Readings;
}

void FPlayCheckBurstManager::OnViewportRenderedCaptureFrame(FViewport* RenderedViewport)
{
	// Fires for every viewport FViewport::Draw renders, editor panels included, so the conditions
	// that make this draw OURS are tested before anything else is read.
	//
	// IsCapturing() and not State == Capturing: capture.stop moves the state machine to
	// FlushingFrames while the final frame is still due, and that frame has to survive the hand-off or
	// the last frame of every run would be lost. Measured 2026-09-22 with the narrower guard in place:
	// exactly the last frame of each screenshot run went unsampled, 2 of 64.
	if (!IsCapturing() || ActiveOptions.bRealtime)
	{
		return;
	}
	// BY IDENTITY, never through a global slot: only a filmed client's own viewport delivers its frame,
	// and an editor viewport or another client's window drawing first is simply not looked at. The address
	// alone is not the identity -- a viewport destroyed mid-run can leave its address to another one -- so the
	// viewport drawing must also still belong to the filmed player's own viewport client.
	FPlayCheckFilmedClient* const FilmedClient = FilmedClients.FindByPredicate(
		[RenderedViewport](const FPlayCheckFilmedClient& Candidate)
		{
			return Candidate.Viewport == RenderedViewport
				&& RenderedViewport->GetClient() == Candidate.Player.ViewportClient.Get();
		});
	if (FilmedClient == nullptr || FilmedClient->PendingFrameFilename.IsEmpty())
	{
		return;
	}
	// The key every record of this frame is filed under, taken from OUR record and never from the engine.
	const FString FrameFilename = FilmedClient->PendingFrameFilename;
	FilmedClient->PendingFrameFilename.Reset();

	// ONE world for the whole row: the filmed client's own, recorded at Begin.
	UWorld* const SampledWorld = FilmedClient->Player.World.Get();

	// The readings, taken HERE and not at the request, because here is where this frame's pixels and this
	// frame's world state coexist: the scene has been drawn from this tick's view and the pixels are read back
	// below. ReadFrameReadings says what each reading is and why it is read the way it is.
	//
	// Written regardless of ActiveOptions.bCameraTelemetry: that flag is the burned-in stamp's off switch, and
	// suppressing the record as well would make a reviewer who wanted clean footage lose the data too.
	APlayerController* ViewingController = nullptr;
	const FPlayCheckFrameReadings Readings = UE::PlayCheck::ReadFrameReadings(SampledWorld, ViewingController);
	const double FrameWorldElapsedTime = Readings.WorldElapsedTime;
	const int32 FrameWorldTickCounter = Readings.WorldTickCounter;
	const FPlayCheckFrameEngineClock& FrameEngineClock = Readings.EngineClock;
	FilmedClient->CapturedFrameTimingsByFilename.Add(
		FrameFilename, TPair<double, int32>(FrameWorldElapsedTime, FrameWorldTickCounter));
	FilmedClient->CapturedFrameEngineClockByFilename.Add(FrameFilename, FrameEngineClock);
	// Beside the world clock, and unaffected by time dilation, so the pair of them tells a reader
	// whether an uneven cadence came from the sim or from outside the engine.
	const double FrameWallClock = FPlatformTime::Seconds();
	FilmedClient->CapturedFrameWallClockByFilename.Add(FrameFilename, FrameWallClock);

	// A frame with no possessed player has a legitimate absence of camera readings -- a capture can be filmed
	// before possession -- so this is an absence and not a fault. It is LOGGED rather than skipped silently,
	// because a sentinel row sits in a file that claims its rows describe their pixels.
	if (SampledWorld == nullptr)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: frame %ls of player %d was drawn after its world was gone -- both its clocks and its eight camera fields carry their sentinels",
			*FrameFilename, FilmedClient->Player.Number);
	}
	else if (!Readings.Camera.IsSet())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: frame %ls of player %d has no player camera manager to read (player_controller=%p) -- its eight camera fields carry their sentinels",
			*FrameFilename, FilmedClient->Player.Number, ViewingController);
	}
	else
	{
		FilmedClient->CapturedFrameCameraByFilename.Add(FrameFilename, Readings.Camera.GetValue());
	}

	if (bGpuRecorderRun)
	{
		// The same readings again by engine frame, which is how the frame's mp4_frames.jsonl line finds them.
		FilmedClient->RealtimeReadingsByEngineFrame.Add(static_cast<int64>(GFrameCounter), Readings);
		FilmedClient->RealtimeStillEngineFrameByFilename.Add(FrameFilename, static_cast<int64>(GFrameCounter));
		FilmedClient->Player.Controller = ViewingController;
		FilmedClient->PlayerRef = UE::PlayCheck::MakePlayerRef(FilmedClient->Player);
		FilmFrameWithRecorder(*FilmedClient, FrameFilename, *RenderedViewport);
		return;
	}

	// The pixels. Show-UI on: the game viewport WIDGET's region of the window's own present of this engine frame, which
	// holds the 3D view, the HUD canvas, UMG and the debug canvas, and is restricted to the widget's rect, so the client
	// playing in the level editor's viewport is filmed without the editor around it. FrameReader reads it back a few
	// frames later and Tick collects it (HarvestWindowFrames). Nothing is redrawn for it: a Slate screenshot here painted
	// and ticked the game's UMG a second time inside this draw. PlayCheck's own overlays were hidden for this frame when
	// it fell due, so the frame keeps the game's HUD, UMG and debug canvas and loses only what PlayCheck itself drew.
	// Show-UI off: the viewport's render target, which holds the 3D view and the HUD canvas -- the texture
	// UGameViewportClient::ProcessScreenShots reads -- copied by a render command enqueued behind this draw. Either way the
	// copy goes through the client's FrameRing and nothing waits for the render thread or the GPU unless every slot is in
	// flight.
	UGameViewportClient* const ViewportClient = FilmedClient->Player.ViewportClient.Get();
	// Its FViewport is the one drawing, so the client that owns it is alive.
	check(ViewportClient);
	const TSharedPtr<SViewport> ViewportWidget = ViewportClient->GetGameViewportWidget();
	const TSharedPtr<SWindow> Window = ViewportClient->GetWindow();
	if (ActiveOptions.bShowUI && FrameReader.IsValid() && Window.IsValid() && ViewportWidget.IsValid())
	{
		if (!ReserveFrameReadback(*FilmedClient, FrameFilename))
		{
			return;
		}
		FrameReader->Request(*Window, *ViewportWidget, GFrameCounter, FString::Printf(TEXT("%d|%s"), FilmedClient->Player.Number, *FrameFilename),
			FilmedClient->FrameRing.ToSharedRef());
		FilmedClient->FrameSource = PlayCheckFrameSourceOnScreen;
		FilmedClient->Player.Controller = ViewingController;
		FilmedClient->PlayerRef = UE::PlayCheck::MakePlayerRef(FilmedClient->Player);
		if (IsPlayCheckJoinDiagnosticsEnabled())
		{
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: join drawn viewport=%p player=%d pending_file=%ls gframe=%llu world_elapsed_time=%.6f world_tick_counter=%d world_time_seconds=%.6f wall_clock_time=%.6f read=from_present",
				RenderedViewport, FilmedClient->Player.Number, *FrameFilename, GFrameCounter, FrameWorldElapsedTime,
				FrameWorldTickCounter, FrameEngineClock.WorldTimeSeconds, FrameWallClock);
		}
		return;
	}
	// The engine falls back to the render target the same way when there is no window to take the
	// widget from, which in this plugin means a -game process without Slate.
	if (ActiveOptions.bShowUI)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: frame %ls of player %d asked for show_ui but the player has no window or viewport widget -- read from the render target, without UMG or the debug canvas",
			*FrameFilename, FilmedClient->Player.Number);
	}
	const FIntPoint FrameSize = RenderedViewport->GetRenderTargetTextureSizeXY();

	// The pixel half of the join diagnostic (cvar capture.JoinDiagnostics): a statement of exactly what
	// was recorded, for which player and which frame. Paired with the request line, the gap between them
	// is the one engine frame a due frame waits to be drawn.
	if (IsPlayCheckJoinDiagnosticsEnabled())
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: join drawn viewport=%p player=%d pending_file=%ls gframe=%llu world_elapsed_time=%.6f world_tick_counter=%d world_time_seconds=%.6f wall_clock_time=%.6f size=%dx%d read_back=queued",
			RenderedViewport, FilmedClient->Player.Number, *FrameFilename, GFrameCounter, FrameWorldElapsedTime,
			FrameWorldTickCounter, FrameEngineClock.WorldTimeSeconds, FrameWallClock, FrameSize.X, FrameSize.Y);
	}

	const bool bAnyFrameStillDue = FilmedClients.ContainsByPredicate([](const FPlayCheckFilmedClient& Candidate)
	{
		return !Candidate.PendingFrameFilename.IsEmpty();
	});
	if (!bAnyFrameStillDue)
	{
		RestoreScreenMessagesIfSuppressed();
	}

	if (FrameSize.X <= 0 || FrameSize.Y <= 0)
	{
		NoteLostFrame(*FilmedClient, FrameFilename, TEXT("readback_empty"), FString::Printf(TEXT("%dx%d render target"), FrameSize.X, FrameSize.Y));
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: frame %ls of player %d could not be read back from its viewport (%dx%d render target) -- listed in manifest.json missing_frames (token %llu)",
			*FrameFilename, FilmedClient->Player.Number, FrameSize.X, FrameSize.Y, ActiveRunToken);
		return;
	}
	if (!ReserveFrameReadback(*FilmedClient, FrameFilename))
	{
		return;
	}
	FPlayCheckReadbackTag Tag;
	Tag.Key = FString::Printf(TEXT("%d|%s"), FilmedClient->Player.Number, *FrameFilename);
	Tag.Cookie = static_cast<int64>(GFrameCounter);
	// Behind this frame's scene and canvas commands and before its EndRenderFrame, so the pixels are this draw's. The viewport
	// outlives the command: destroying it flushes rendering commands first.
	ENQUEUE_RENDER_COMMAND(PlayCheckCaptureViewportFrame)(
		[Ring = FilmedClient->FrameRing.ToSharedRef(), RenderedViewport, FrameSize, Tag = MoveTemp(Tag)](FRHICommandListImmediate& RHICmdList) mutable
		{
			// The viewport's own target, or in -game the window's backbuffer, left in SRVMask as the Realtime composite leaves it.
			const FTextureRHIRef Source = RenderedViewport->GetRenderTargetTexture();
			Ring->EnqueueCopyWithTransitions_RenderThread(RHICmdList, Source.GetReference(), FIntRect(FIntPoint::ZeroValue, FrameSize),
				ERHIAccess::SRVMask, MoveTemp(Tag));
			Ring->Poll_RenderThread();
		});
	FilmedClient->FrameSize = FrameSize;
	FilmedClient->FrameSource = PlayCheckFrameSourceRenderTarget;
	FilmedClient->Player.Controller = ViewingController;
	FilmedClient->PlayerRef = UE::PlayCheck::MakePlayerRef(FilmedClient->Player);
}

bool FPlayCheckBurstManager::ReserveFrameReadback(FPlayCheckFilmedClient& FilmedClient, const FString& FrameFilename)
{
	double WaitedSeconds = 0.0;
	const FPlayCheckReadbackRing::EReserveResult Reserve = FilmedClient.FrameRing.IsValid()
		? FilmedClient.FrameRing->ReserveOrWait(MaxSecondsWaitingForReadbackSlot, WaitedSeconds)
		: FPlayCheckReadbackRing::EReserveResult::Stopped;
	if (WaitedSeconds > 0.0)
	{
		++FilmedClient.ReadbackWaits;
		FilmedClient.ReadbackWaitSecondsMax = FMath::Max(FilmedClient.ReadbackWaitSecondsMax, WaitedSeconds);
	}
	if (Reserve == FPlayCheckReadbackRing::EReserveResult::Reserved)
	{
		return true;
	}
	++FilmedClient.ReadbackDropped;
	const FString Why = Reserve == FPlayCheckReadbackRing::EReserveResult::Stalled
		? FString(TEXT("found every readback slot held by a frame its window has not presented (minimized, hidden or not drawn)"))
		: Reserve == FPlayCheckReadbackRing::EReserveResult::Stopped
		? FString(TEXT("came due after its readback ring stopped"))
		: FString::Printf(TEXT("found every readback in flight even after waiting %.0f ms"), WaitedSeconds * 1000.0);
	NoteLostFrame(FilmedClient, FrameFilename, TEXT("readback_slot"), Why);
	UE_LOGF(LogPlayCheck, Warning,
		"FPlayCheckBurstManager: frame %ls of player %d %ls -- listed in manifest.json missing_frames and counted in capture_readback_dropped (token %llu)",
		*FrameFilename, FilmedClient.Player.Number, *Why, ActiveRunToken);
	return false;
}

void FPlayCheckBurstManager::QueueFramePngWrite(FPlayCheckFilmedClient& FilmedClient, const FString& FrameFilename, const FIntPoint& Size,
	const int64 FrameBytes, TUniqueFunction<bool(TArray<FColor>&)> MakePixels, const bool bRecorderStill)
{
	// Each pending write holds a full frame of pixels, so past either cap this client's oldest writes are
	// waited for before this one is queued. A frame already read back is never dropped -- a Fixed run
	// promises its exact frame count, as the synchronous writes before these did -- and the wait is the
	// backpressure that keeps the pixels in flight bounded. Writes that already finished are delivered first,
	// so only a write still running counts as waited for.
	HarvestClientFrameWrites(FilmedClient, /*WritesToWaitFor=*/0);
	const int32 WritesWaitedForBefore = FilmedClient.PngWritesWaitedFor;
	const double BackpressureStartSeconds = FPlatformTime::Seconds();
	while (!FilmedClient.PendingPngWrites.IsEmpty()
		&& (FilmedClient.PendingPngWrites.Num() >= MaxPendingPngWrites || FilmedClient.PendingPngBytes + FrameBytes > MaxPendingPngBytes))
	{
		HarvestClientFrameWrites(FilmedClient, /*WritesToWaitFor=*/1);
		++FilmedClient.PngWritesWaitedFor;
	}
	if (FilmedClient.PngWritesWaitedFor != WritesWaitedForBefore)
	{
		const int32 WritesWaitedForNow = FilmedClient.PngWritesWaitedFor - WritesWaitedForBefore;
		const double BackpressureMilliseconds = (FPlatformTime::Seconds() - BackpressureStartSeconds) * 1000.0;
		if (WritesWaitedForBefore == 0)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: frame %ls of player %d waited %.1f ms for %d of its PNG writes to finish before it could be queued -- at most %d writes and %lld MB may be pending per client, so compression is pacing the capture (said once per client; token %llu)",
				*FrameFilename, FilmedClient.Player.Number, BackpressureMilliseconds, WritesWaitedForNow, MaxPendingPngWrites,
				MaxPendingPngBytes / (1024 * 1024), ActiveRunToken);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Verbose,
				"FPlayCheckBurstManager: frame %ls of player %d waited %.1f ms for %d PNG write(s) at the pending-write cap (%d so far, token %llu)",
				*FrameFilename, FilmedClient.Player.Number, BackpressureMilliseconds, WritesWaitedForNow, FilmedClient.PngWritesWaitedFor,
				ActiveRunToken);
		}
	}

	// Compressing a full-resolution PNG takes tens of milliseconds, which on the game thread, inside a
	// viewport's draw, would stall every client drawn after it.
	IImageWrapperModule* const ImageWrapperModule =
		&FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	FPlayCheckFramePngWrite& Write = FilmedClient.PendingPngWrites.AddDefaulted_GetRef();
	Write.Filename = FrameFilename;
	Write.Bytes = FrameBytes;
	Write.bRecorderStill = bRecorderStill;
	FilmedClient.PendingPngBytes += FrameBytes;
	Write.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[ImageWrapperModule, MakePixels = MoveTemp(MakePixels), Width = Size.X, Height = Size.Y,
			FullPath = FilmedClient.OutputDirectory / FrameFilename]() mutable
		{
			TArray<FColor> Pixels;
			if (!MakePixels(Pixels) || Pixels.Num() != Width * Height)
			{
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: no %dx%d pixels to encode as %ls (%d made)", Width, Height, *FullPath, Pixels.Num());
				return false;
			}
			// Opaque, as the engine makes every regular screenshot: a render-target read returns 0 alpha.
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			const TSharedPtr<IImageWrapper> Writer = ImageWrapperModule->CreateImageWrapper(EImageFormat::PNG);
			check(Writer.IsValid());
			if (!Writer->SetRaw(Pixels.GetData(), static_cast<int64>(Pixels.Num()) * sizeof(FColor), Width, Height, ERGBFormat::BGRA, 8))
			{
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: could not encode %ls as a PNG", *FullPath);
				return false;
			}
			if (!FFileHelper::SaveArrayToFile(Writer->GetCompressed(/*Quality=*/0), *FullPath))
			{
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: could not write %ls", *FullPath);
				return false;
			}
			return true;
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	UE_LOGF(LogPlayCheck, Verbose,
		"FPlayCheckBurstManager: frame %ls of player %d read back at %dx%d on engine frame %llu; writing it on a worker task (token %llu)",
		*FrameFilename, FilmedClient.Player.Number, Size.X, Size.Y, GFrameCounter, ActiveRunToken);
}

void FPlayCheckBurstManager::HarvestWindowFrames(const EWindowFrameHarvest Mode)
{
	TArray<FPlayCheckWindowFrame> Frames;
	if (FrameReader.IsValid())
	{
		if (Mode == EWindowFrameHarvest::Harvest)
		{
			FrameReader->Harvest(Frames);
		}
		else
		{
			// First, so no present copies into a ring once the rings stop.
			FrameReader->Stop(Frames);
			FrameReader.Reset();
		}
	}
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (!FilmedClient.FrameRing.IsValid())
		{
			continue;
		}
		FPlayCheckReadbackRing& Ring = *FilmedClient.FrameRing;
		if (Mode == EWindowFrameHarvest::Harvest)
		{
			// Lands copies while no present or draw polls the ring.
			Ring.Poll();
		}
		else
		{
			Ring.Stop(Mode == EWindowFrameHarvest::StopAndWait ? FPlayCheckReadbackRing::EStopMode::WaitForInFlight : FPlayCheckReadbackRing::EStopMode::FailInFlight);
		}
		TArray<FPlayCheckReadbackFrame> Readbacks;
		Ring.Harvest(Readbacks);
		for (FPlayCheckReadbackFrame& Readback : Readbacks)
		{
			Frames.Add(FPlayCheckWindowFrame::FromReadback(MoveTemp(Readback)));
		}
		if (Mode != EWindowFrameHarvest::Harvest)
		{
			const FPlayCheckReadbackRingStats Stats = Ring.GetStats();
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: player %d's readback ring -- %lld copies, %lld failed, %lld waits for a slot (longest %.1f ms, p95 %.1f ms), %lld overflows, %lld dropped (%lld with every slot held by an unpresented frame), at most %d of %d in flight, %lld MB staging at most (token %llu)",
				FilmedClient.Player.Number, Stats.Copies, Stats.Failures, Stats.Waits, Stats.WaitSecondsMax * 1000.0, Stats.WaitSecondsP95 * 1000.0,
				Stats.Overflows, Stats.FullRefusals, Stats.StalledRefusals, Stats.MaxInFlight, Ring.GetDepth(), Stats.PeakStagingBytes / (1024 * 1024), ActiveRunToken);
			FilmedClient.FrameRing.Reset();
		}
	}
	for (FPlayCheckWindowFrame& Frame : Frames)
	{
		// The key OnViewportRenderedCaptureFrame asked under: "<player number>|<frame filename>".
		FString PlayerNumberText;
		FString FrameFilename;
		verify(Frame.Key.Split(TEXT("|"), &PlayerNumberText, &FrameFilename));
		const int32 PlayerNumber = FCString::Atoi(*PlayerNumberText);
		FPlayCheckFilmedClient* const FilmedClient = FilmedClients.FindByPredicate([PlayerNumber](const FPlayCheckFilmedClient& Candidate)
		{
			return Candidate.Player.Number == PlayerNumber;
		});
		check(FilmedClient);
		if (!Frame.Error.IsEmpty())
		{
			NoteLostFrame(*FilmedClient, FrameFilename, TEXT("readback_failed"), Frame.Error);
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: frame %ls of player %d could not be read back: %ls -- listed in manifest.json missing_frames (token %llu)",
				*FrameFilename, PlayerNumber, *Frame.Error, ActiveRunToken);
			continue;
		}
		if (!UE::PlayCheck::IsConvertedSurfaceFormat(Frame.Format))
		{
			NoteLostFrame(*FilmedClient, FrameFilename, TEXT("unconverted_format"), GPixelFormats[Frame.Format].Name);
			if (!bUnconvertedReadbackFormatWarned)
			{
				bUnconvertedReadbackFormatWarned = true;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: frame %ls of player %d was read back as %ls, which PlayCheck has no conversion to 8-bit BGRA for -- it and every later such frame are listed in manifest.json missing_frames (said once a run; token %llu)",
					*FrameFilename, PlayerNumber, GPixelFormats[Frame.Format].Name, ActiveRunToken);
			}
			continue;
		}
		FilmedClient->FrameSize = Frame.Size;
		// The surface is held until the worker converts it, beside the converted pixels.
		const int64 FrameBytes = Frame.SurfaceBytes.Num() + static_cast<int64>(Frame.Size.X) * Frame.Size.Y * sizeof(FColor);
		QueueFramePngWrite(*FilmedClient, FrameFilename, Frame.Size, FrameBytes,
			[SurfaceBytes = MoveTemp(Frame.SurfaceBytes), Format = Frame.Format, Size = Frame.Size](TArray<FColor>& OutPixels)
			{
				UE::PlayCheck::ConvertSurfaceToBGRA(SurfaceBytes.GetData(), Size.X, Size.X, Size.Y, Format, OutPixels);
				return true;
			});
	}
}

void FPlayCheckBurstManager::RestoreHiddenOverlays()
{
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		FilmedClient.HiddenOverlays.Reset();
	}
}

void FPlayCheckBurstManager::HarvestFrameWrites(const bool bWait)
{
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		HarvestClientFrameWrites(FilmedClient, bWait ? FilmedClient.PendingPngWrites.Num() : 0);
	}
}

void FPlayCheckBurstManager::HarvestClientFrameWrites(FPlayCheckFilmedClient& FilmedClient, const int32 WritesToWaitFor)
{
	check(IsInGameThread());
	int32 Harvested = 0;
	while (Harvested < FilmedClient.PendingPngWrites.Num()
		&& (Harvested < WritesToWaitFor || FilmedClient.PendingPngWrites[Harvested].Task.IsCompleted()))
	{
		// GetResult waits for a write still running.
		FPlayCheckFramePngWrite& Write = FilmedClient.PendingPngWrites[Harvested];
		FilmedClient.PendingPngBytes -= Write.Bytes;
		if (Write.bRecorderStill)
		{
			// The frame is in its recorder's mp4 either way: only its still is at stake.
			if (Write.Task.GetResult())
			{
				FilmedClient.RecorderStillFilenames.Add(Write.Filename);
			}
			else
			{
				++FilmedClient.RecorderFailedStillWrites;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: the still of frame %ls of player %d could not be written to %ls -- the frame keeps its row and its place in the mp4, and is counted in realtime_dropped_stills (token %llu)",
					*Write.Filename, FilmedClient.Player.Number, *FilmedClient.OutputDirectory, ActiveRunToken);
			}
		}
		else if (Write.Task.GetResult())
		{
			FilmedClient.CapturedFrameFilenames.Add(Write.Filename);
			++FilmedClient.DeliveredFrameCount;
			UE_LOGF(LogPlayCheck, Verbose,
				"FPlayCheckBurstManager: frame %ls of player %d is on disk (%d of %d requested, token %llu)",
				*Write.Filename, FilmedClient.Player.Number, FilmedClient.DeliveredFrameCount, RequestedFrameCount, ActiveRunToken);
		}
		else
		{
			NoteLostFrame(FilmedClient, Write.Filename, TEXT("png_write_failed"), FilmedClient.OutputDirectory);
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: frame %ls of player %d could not be written to %ls -- listed in manifest.json missing_frames (token %llu)",
				*Write.Filename, FilmedClient.Player.Number, *FilmedClient.OutputDirectory, ActiveRunToken);
		}
		++Harvested;
	}
	FilmedClient.PendingPngWrites.RemoveAt(0, Harvested);
}

int32 FPlayCheckBurstManager::CountSettledFrames() const
{
	int32 SettledFrames = 0;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		SettledFrames += FilmedClient.DeliveredFrameCount + FilmedClient.MissingFrameFilenames.Num();
	}
	return SettledFrames;
}

bool FPlayCheckBurstManager::HasOutstandingFrames() const
{
	return (FrameReader.IsValid() && FrameReader->GetOutstandingCount() > 0)
		|| FilmedClients.ContainsByPredicate([](const FPlayCheckFilmedClient& FilmedClient)
		{
			return !FilmedClient.PendingFrameFilename.IsEmpty() || !FilmedClient.PendingPngWrites.IsEmpty()
				|| (FilmedClient.FrameRing.IsValid() && FilmedClient.FrameRing->GetOutstandingCount() > 0)
				|| (FilmedClient.bRecorderRows && FilmedClient.Recorder.IsValid() && FilmedClient.Recorder->GetOutstandingPacedCount() > 0);
		});
}

void FPlayCheckBurstManager::FilmFrameWithRecorder(FPlayCheckFilmedClient& FilmedClient, const FString& FrameFilename, FViewport& RenderedViewport)
{
	check(IsInGameThread() && bGpuRecorderRun);
	const bool bAnyFrameStillDue = FilmedClients.ContainsByPredicate([](const FPlayCheckFilmedClient& Candidate)
	{
		return !Candidate.PendingFrameFilename.IsEmpty();
	});
	if (!bAnyFrameStillDue)
	{
		RestoreScreenMessagesIfSuppressed();
	}
	if (!FilmedClient.Recorder.IsValid())
	{
		// Its recorder could not start; Begin warned why.
		NoteLostFrame(FilmedClient, FrameFilename, TEXT("no_encoder"), FilmedClient.RealtimeNoFootageCause);
		return;
	}
	FPlayCheckPacedFrame Frame{ .Key = FrameFilename, .TimeHns = PendingFrameTimeHns, .EngineFrame = GFrameCounter,
		.bStill = ActiveOptions.Stills == EPlayCheckBurstStills::Auto && PendingFrameNumber % FMath::Max(1, ActiveOptions.SampleEveryEncodedFrames) == 0 };
	if (FilmedClient.FrameSource == PlayCheckFrameSourceOnScreen)
	{
		FilmedClient.Recorder->FilmPresentedFrame(MoveTemp(Frame));
	}
	else
	{
		FilmedClient.Recorder->FilmViewportFrame(RenderedViewport, MoveTemp(Frame));
	}
}

void FPlayCheckBurstManager::HarvestRecorderFrames()
{
	check(IsInGameThread());
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.bRecorderRows && FilmedClient.Recorder.IsValid())
		{
			FilmedClient.Recorder->Pump();
			HarvestRecorderClient(FilmedClient);
		}
	}
}

void FPlayCheckBurstManager::HarvestRecorderClient(FPlayCheckFilmedClient& FilmedClient)
{
	check(FilmedClient.Recorder.IsValid());
	TArray<FPlayCheckPacedOutcome> Outcomes;
	FilmedClient.Recorder->TakePacedOutcomes(Outcomes);
	for (const FPlayCheckPacedOutcome& Outcome : Outcomes)
	{
		if (Outcome.bFilmed)
		{
			FilmedClient.CapturedFrameFilenames.Add(Outcome.Key);
			++FilmedClient.DeliveredFrameCount;
			continue;
		}
		NoteLostFrame(FilmedClient, Outcome.Key, Outcome.LostReason, Outcome.LostDetail);
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: frame %ls of player %d did not reach its recorder (%ls: %ls) -- listed in manifest.json missing_frames (token %llu)",
			*Outcome.Key, FilmedClient.Player.Number, Outcome.LostReason, *Outcome.LostDetail, ActiveRunToken);
	}
	TArray<FPlayCheckPacedStill> Stills;
	FilmedClient.Recorder->TakePacedStills(Stills);
	for (FPlayCheckPacedStill& Still : Stills)
	{
		FilmedClient.CaptureFrameSize = Still.Size;
		// The surface is held until the worker converts it, beside the converted pixels.
		const int64 FrameBytes = Still.SurfaceBytes.Num() + static_cast<int64>(Still.Size.X) * Still.Size.Y * sizeof(FColor);
		QueueFramePngWrite(FilmedClient, Still.Key, Still.Size, FrameBytes,
			[SurfaceBytes = MoveTemp(Still.SurfaceBytes), Format = Still.Format, Size = Still.Size](TArray<FColor>& OutPixels)
			{
				UE::PlayCheck::ConvertSurfaceToBGRA(SurfaceBytes.GetData(), Size.X, Size.X, Size.Y, Format, OutPixels);
				return true;
			}, /*bRecorderStill=*/true);
	}
}

void FPlayCheckBurstManager::StopPacedRecorders()
{
	check(IsInGameThread());
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (!FilmedClient.bRecorderRows || !FilmedClient.Recorder.IsValid())
		{
			continue;
		}
		FPlayCheckRealtimeRecorder& Recorder = *FilmedClient.Recorder;
		Recorder.Stop();
		// Stop settles what was still on its way: present requests no present took, and the stills its ring held.
		HarvestRecorderClient(FilmedClient);
		HarvestClientFrameWrites(FilmedClient, FilmedClient.PendingPngWrites.Num());
		TakeRecorderMp4(FilmedClient, Recorder);
		const FPlayCheckPacedStats Stats = Recorder.GetPacedStats();
		FilmedClient.RecorderEncoderWaits = Stats.EncoderWaits;
		FilmedClient.RecorderEncoderWaitSecondsMax = Stats.EncoderWaitSecondsMax;
		FilmedClient.ReadbackWaits = static_cast<int32>(Stats.Readback.Waits);
		FilmedClient.ReadbackWaitSecondsMax = Stats.Readback.WaitSecondsMax;
		FilmedClient.ReadbackDropped = static_cast<int32>(Stats.Readback.FullRefusals);
		FilmedClient.RealtimeDroppedStills = Stats.LostStills + FilmedClient.RecorderFailedStillWrites;
		FilmedClient.RecorderMp4TimeOriginHns = Recorder.GetMp4TimeOriginHns();
		FilmedClient.CaptureFrameSize = Recorder.GetPacedCaptureSize();
		FilmedClient.FrameSize = FilmedClient.CaptureFrameSize;

		// A row is a frame the mp4 holds: one the encoder took and the mp4 lacks was not filmed after all.
		TMap<int64, int32> Mp4FrameByEngineFrame;
		for (int32 Mp4FrameIndex = 0; Mp4FrameIndex < FilmedClient.RealtimeMp4Frames.Num(); ++Mp4FrameIndex)
		{
			Mp4FrameByEngineFrame.Add(FilmedClient.RealtimeMp4Frames[Mp4FrameIndex].EngineFrame, Mp4FrameIndex);
		}
		FilmedClient.RecorderMp4FrameByFilename.Reset();
		const FString NoMp4Detail = FilmedClient.RealtimeMp4Status == TEXT("ok") ? FString(TEXT("the encoder took the frame and returned no packet for it"))
			: FString::Printf(TEXT("mp4_status %s%s%s"), *FilmedClient.RealtimeMp4Status, FilmedClient.RealtimeMp4Error.IsEmpty() ? TEXT("") : TEXT(": "), *FilmedClient.RealtimeMp4Error);
		int32 FramesNotInMp4 = 0;
		for (int32 FrameIndex = FilmedClient.CapturedFrameFilenames.Num() - 1; FrameIndex >= 0; --FrameIndex)
		{
			const FString Filename = FilmedClient.CapturedFrameFilenames[FrameIndex];
			const int64* const EngineFrame = FilmedClient.RealtimeStillEngineFrameByFilename.Find(Filename);
			const int32* const Mp4Frame = EngineFrame != nullptr ? Mp4FrameByEngineFrame.Find(*EngineFrame) : nullptr;
			if (Mp4Frame != nullptr)
			{
				FilmedClient.RecorderMp4FrameByFilename.Add(Filename, *Mp4Frame);
				continue;
			}
			++FramesNotInMp4;
			FilmedClient.CapturedFrameFilenames.RemoveAt(FrameIndex);
			--FilmedClient.DeliveredFrameCount;
			NoteLostFrame(FilmedClient, Filename, TEXT("encoder_dropped"), NoMp4Detail);
		}
		if (FramesNotInMp4 > 0)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %d frame(s) player %d's recorder took are not in its mp4 (%ls) -- listed in manifest.json missing_frames (token %llu)",
				FramesNotInMp4, FilmedClient.Player.Number, *NoMp4Detail, ActiveRunToken);
		}
		// A still is listed with its frame's row, or not at all.
		for (TSet<FString>::TIterator StillIterator = FilmedClient.RecorderStillFilenames.CreateIterator(); StillIterator; ++StillIterator)
		{
			if (!FilmedClient.RecorderMp4FrameByFilename.Contains(*StillIterator))
			{
				IFileManager::Get().Delete(*(FilmedClient.OutputDirectory / *StillIterator), /*RequireExists=*/false, /*EvenReadOnly=*/false, /*Quiet=*/true);
				StillIterator.RemoveCurrent();
			}
		}
		if (FilmedClient.DeliveredFrameCount > 0 && FilmedClient.RecorderStillFilenames.IsEmpty() && ActiveOptions.Stills == EPlayCheckBurstStills::Auto)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: player %d's %d frame(s) are in its mp4 and none of the stills stills=auto asks for was kept (%d lost) -- manifest.json lists no frame PNG and counts them in realtime_dropped_stills (token %llu)",
				FilmedClient.Player.Number, FilmedClient.DeliveredFrameCount, FilmedClient.RealtimeDroppedStills, ActiveRunToken);
		}
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: recorder for player %d stopped -- %d frame(s) in its mp4 at %dx%d (%ls), %d exact still(s), %d lost still(s), mp4_status=%ls, encoder waits %d (longest %.1f ms), readback waits %d (longest %.1f ms, %d refused), encoder %ls (token %llu)",
			FilmedClient.Player.Number, FilmedClient.DeliveredFrameCount, FilmedClient.FrameSize.X, FilmedClient.FrameSize.Y, *FilmedClient.FrameSource,
			FilmedClient.RecorderStillFilenames.Num(), FilmedClient.RealtimeDroppedStills, *FilmedClient.RealtimeMp4Status, Stats.EncoderWaits,
			Stats.EncoderWaitSecondsMax * 1000.0, FilmedClient.ReadbackWaits, FilmedClient.ReadbackWaitSecondsMax * 1000.0, FilmedClient.ReadbackDropped,
			FilmedClient.bRealtimeSoftwareEncode ? TEXT("software") : TEXT("hardware or none"), ActiveRunToken);
		FilmedClient.Recorder.Reset();
	}
}

void FPlayCheckBurstManager::MarkPendingFrameNotDrawn(FPlayCheckFilmedClient& FilmedClient, const TCHAR* const Why)
{
	if (FilmedClient.PendingFrameFilename.IsEmpty())
	{
		return;
	}
	++FilmedClient.FramesNotDrawn;
	NoteLostFrame(FilmedClient, FilmedClient.PendingFrameFilename, TEXT("not_drawn"), Why);
	UE_LOGF(LogPlayCheck, Warning,
		"FPlayCheckBurstManager: frame %ls of %ls was not drawn %ls (minimized, zero-size or not drawing) -- listed in manifest.json missing_frames and counted in frames_not_drawn=%d (token %llu)",
		*FilmedClient.PendingFrameFilename, *UE::PlayCheck::DescribePlayer(FilmedClient.Player), Why, FilmedClient.FramesNotDrawn, ActiveRunToken);
	FilmedClient.PendingFrameFilename.Reset();
}

void FPlayCheckBurstManager::NoteLostFrame(FPlayCheckFilmedClient& FilmedClient, const FString& FrameFilename, const TCHAR* const Reason,
	const FString& Detail)
{
	FilmedClient.MissingFrameFilenames.Add(FrameFilename);
	++FilmedClient.LostFrameReasons.FindOrAdd(Reason);
	// Frames are noted as their loss is found, not in frame order: a copy that fails when its ring stops is noted after
	// later frames that found no slot. A client's names differ only in the frame number, so the shorter, then the lesser,
	// is the earlier frame.
	const FString& Earliest = FilmedClient.EarliestLostFrameFilename;
	if (Earliest.IsEmpty() || FrameFilename.Len() < Earliest.Len() || (FrameFilename.Len() == Earliest.Len() && FrameFilename < Earliest))
	{
		FilmedClient.EarliestLostFrameFilename = FrameFilename;
		FilmedClient.EarliestLostFrame = FString::Printf(TEXT("%s (%s%s%s)"), *FrameFilename, Reason, Detail.IsEmpty() ? TEXT("") : TEXT(": "), *Detail);
	}
}

FString FPlayCheckBurstManager::MakePlayerFailureCause(const int32 PlayerNumber, const FString& Cause)
{
	return Cause.IsEmpty() || PlayerNumber == INDEX_NONE ? Cause : FString::Printf(TEXT("player %d: %s"), PlayerNumber, *Cause);
}

FString FPlayCheckBurstManager::DescribeRhiHint(const bool bUsingNullRhi, const FString& AdapterName)
{
	if (bUsingNullRhi)
	{
		return TEXT("the RHI is NullRHI, which draws nothing");
	}
	if (AdapterName.Contains(TEXT("Basic Render")) || AdapterName.Contains(TEXT("WARP")))
	{
		return FString::Printf(
			TEXT("the editor renders on %s, the software adapter Windows falls back to when a GPU driver did not recover from a crash: restart the machine or reinstall the driver"),
			*AdapterName);
	}
	return FString();
}

FString FPlayCheckBurstManager::DescribeNoFrameCause(const FPlayCheckFilmedClient& FilmedClient, const bool bRealtime, const int32 RequestedFrameCount,
	const int32 WarmupFramesRemaining, const FString& RhiHint)
{
	FString Cause;
	if (FilmedClient.Player.Number == INDEX_NONE)
	{
		Cause = TEXT("no play session was live when the capture began");
	}
	else if (bRealtime)
	{
		Cause = FilmedClient.RealtimeNoFootageCause;
	}
	else if (FilmedClient.Viewport == nullptr)
	{
		Cause = TEXT("the player has no game viewport, so no frame of it can be drawn");
	}
	else if (RequestedFrameCount == 0)
	{
		Cause = WarmupFramesRemaining > 0
			? FString::Printf(TEXT("no frame was requested: the run ended %d frames before its warm-up did"), WarmupFramesRemaining)
			: FString(TEXT("no frame was requested before the run ended"));
	}
	else if (FilmedClient.LostFrameReasons.IsEmpty())
	{
		Cause = FString::Printf(TEXT("%d frames were requested and none was delivered or listed missing"), RequestedFrameCount);
	}
	else
	{
		TArray<FString> Counts;
		for (const TPair<FString, int32>& Lost : FilmedClient.LostFrameReasons)
		{
			Counts.Add(FString::Printf(TEXT("%s %d"), *Lost.Key, Lost.Value));
		}
		Counts.Sort();
		Cause = FString::Printf(TEXT("%d of %d requested frames were lost (%s); the earliest was %s"), FilmedClient.MissingFrameFilenames.Num(),
			RequestedFrameCount, *FString::Join(Counts, TEXT(", ")), *FilmedClient.EarliestLostFrame);
		if (FilmedClient.bRecorderRows && !FilmedClient.RealtimeNoFootageCause.IsEmpty())
		{
			Cause += TEXT("; ") + FilmedClient.RealtimeNoFootageCause;
		}
	}
	return RhiHint.IsEmpty() ? Cause : Cause + TEXT("; ") + RhiHint;
}

FString FPlayCheckBurstManager::GetCombinedMp4Status(const FPlayCheckCrossClientRecord& Record)
{
	return Record.CombinedMp4Status == TEXT("ok") && !Record.CombinedMissingPlayers.IsEmpty() ? FString(TEXT("partial")) : Record.CombinedMp4Status;
}

void FPlayCheckBurstManager::RecordNoFootageCauses()
{
	const FString RhiHint = DescribeRhiHint(GUsingNullRHI, GRHIAdapterName);
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.DeliveredFrameCount > 0 || (ActiveOptions.bRealtime && FilmedClient.RealtimeMp4Status == TEXT("ok"))
			|| !FilmedClient.FailureCause.IsEmpty())
		{
			continue;
		}
		FilmedClient.FailureCause = DescribeNoFrameCause(FilmedClient, ActiveOptions.bRealtime, RequestedFrameCount, WarmupFramesRemaining, RhiHint);
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: token=%llu %ls delivered no frames: %ls", ActiveRunToken,
			FilmedClient.Player.Number == INDEX_NONE ? TEXT("the run") : *FString::Printf(TEXT("player %d"), FilmedClient.Player.Number),
			*FilmedClient.FailureCause);
	}
}

FString FPlayCheckBurstManager::MakeRunFailureCause() const
{
	// Every filmed client, not only those with a share in the result: an abort ends the run before the later ones get theirs.
	TArray<FString> Causes;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (!FilmedClient.FailureCause.IsEmpty())
		{
			Causes.Add(MakePlayerFailureCause(FilmedClient.Player.Number, FilmedClient.FailureCause));
		}
	}
	return FString::Join(Causes, TEXT("; "));
}

static const TCHAR* GetPlayCheckBurstStateName(const EPlayCheckBurstState State)
{
	switch (State)
	{
	case EPlayCheckBurstState::Idle:             return TEXT("Idle");
	case EPlayCheckBurstState::Capturing:        return TEXT("Capturing");
	case EPlayCheckBurstState::FlushingFrames:   return TEXT("FlushingFrames");
	case EPlayCheckBurstState::ComposingSheets:  return TEXT("ComposingSheets");
	case EPlayCheckBurstState::EncodingMp4:      return TEXT("EncodingMp4");
	case EPlayCheckBurstState::Completed:        return TEXT("Completed");
	case EPlayCheckBurstState::Failed:           return TEXT("Failed");
	}
	checkNoEntry();
	return TEXT("Unknown");
}

bool FPlayCheckBurstManager::PrepareForNewRun(FString& OutError)
{
	// Every in-progress state has an owner waiting on its result. Beginning over one used to
	// force-reset it here: its sheets or mp4 were never finished, no result was ever produced, and
	// whoever was waiting on its token -- a Python await, a console watch -- waited forever. Lua
	// reached Begin with no gate at all, so a Lua start mid-compose did exactly that.
	if (State != EPlayCheckBurstState::Idle && State != EPlayCheckBurstState::Completed
		&& State != EPlayCheckBurstState::Failed)
	{
		OutError = FString::Printf(
			TEXT("a capture is still in flight (token=%llu state=%s) -- stop it, or wait until the capture state is Idle"),
			ActiveRunToken, GetPlayCheckBurstStateName(State));
		return false;
	}

	// A finished run holds ActiveRunToken until its result is drained, so a run whose owner died
	// would otherwise block every later capture. Its result is set aside rather than discarded: the
	// owner may be alive and simply not have resumed yet -- a Lua coroutine polls once per tick -- and
	// discarding it left that coroutine waiting on a token that no longer existed.
	if (State != EPlayCheckBurstState::Idle)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: prior run (token=%llu state=%ls) finished but was not yet collected -- setting its result aside for its owner",
			ActiveRunToken, GetPlayCheckBurstStateName(State));
		ParkPendingResult();
		ResetActiveRunState();
	}
	return true;
}

void FPlayCheckBurstManager::ParkPendingResult()
{
	check(PendingResult.IsSet());
	if (ParkedResults.Num() >= MaxParkedResults)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %d set-aside results were never collected -- dropping the oldest (token=%llu tag=%ls)",
			ParkedResults.Num(), ParkedResults[0].RunToken, *ParkedResults[0].Tag);
		ParkedResults.RemoveAt(0);
	}
	ParkedResults.Add(PendingResult.GetValue());
	PendingResult.Reset();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: set aside result token=%llu success=%d (%d awaiting collection)",
		ParkedResults.Last().RunToken, ParkedResults.Last().bSuccess ? 1 : 0, ParkedResults.Num());
}

// The camera director of a filmed client's world, or null with no world.
static const UPlayCheckCameraDirectorSubsystem* FindFilmedCameraDirector(const FPlayCheckFilmedClient& FilmedClient)
{
	const UWorld* const FilmedWorld = FilmedClient.Player.World.Get();
	return FilmedWorld != nullptr ? FilmedWorld->GetSubsystem<UPlayCheckCameraDirectorSubsystem>() : nullptr;
}

uint64 FPlayCheckBurstManager::Begin(const FString& Tag, const FPlayCheckBurstOptions& Options, FString& OutError)
{
	OutError.Reset();

	// A late joiner AddClient asked for joins on a later editor tick: a capture beginning now would choose its players
	// without it, and the new window would take focus mid-capture.
	int32 JoiningPlayer = INDEX_NONE;
	if (FPlayCheckModule::GetSessionControl().IsAddClientPending(JoiningPlayer))
	{
		OutError = FString::Printf(TEXT("AddClient is still adding player %d -- start the capture once it completes"), JoiningPlayer);
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
		return 0;
	}

	// The players to film, resolved against the live world contexts before anything else changes, so a
	// number no live player has is refused with the live players named and no run state touched.
	TArray<FPlayCheckPlayer> Players;
	if (!UE::PlayCheck::ResolvePlayers(Options.Players, Players, OutError))
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
		return 0;
	}
	// A player named explicitly must have a viewport to film. With no selector the default player is
	// filmed exactly as before this selector existed: a default world with no viewport of its own -- an
	// automation test world, a client still joining -- begins with a warning below and delivers nothing.
	if (!Options.Players.IsEmpty())
	{
		for (const FPlayCheckPlayer& Player : Players)
		{
			if (Player.HasViewport())
			{
				continue;
			}
			OutError = Player.Role == EPlayCheckPlayerRole::DedicatedServer
				? FString::Printf(TEXT("player %d is the dedicated server and has no viewport to film -- film a client instead"), Player.Number)
				: FString::Printf(TEXT("player %d has no viewport to film (%s)"), Player.Number, *UE::PlayCheck::DescribePlayer(Player));
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
			return 0;
		}
	}
	// A Headless player draws no world, so there is nothing to film; PlayCheck does not wake it for the shot.
	for (const FPlayCheckPlayer& Player : Players)
	{
		if (Player.RenderMode == EPlayCheckRenderMode::Headless)
		{
			OutError = FString::Printf(
				TEXT("player %d is Headless (world rendering off), so there is nothing to film -- switch it with SetRenderMode Light players [%d] or the console command playcheck.render light player=%d, then capture again"),
				Player.Number, Player.Number, Player.Number);
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
			return 0;
		}
	}
	// ToBurstOptions refuses a size beside show_ui, which films each viewport as shown.
	check(!(Options.bShowUI && Options.Resolution.IsSet() && Options.Resolution.GetValue() != FIntPoint::ZeroValue));
	// Every filmed viewport must take the wanted size before anything is engaged. A player with no viewport (an
	// automation test world) has nothing to size and is left alone.
	if (Options.GetWantedViewportSize().IsSet())
	{
		for (const FPlayCheckPlayer& Player : Players)
		{
			if (!Player.HasViewport())
			{
				continue;
			}
			const UE::PlayCheck::EViewportSizing Sizing = UE::PlayCheck::ClassifyViewportSizing(*Player.ViewportClient);
			if (Sizing == UE::PlayCheck::EViewportSizing::NoSceneViewport)
			{
				OutError = FString::Printf(
					TEXT("player %d's viewport is not a scene viewport, so a capture cannot set its size -- pass Resolution 0,0 to film it at its own size, or turn bShowUI on"),
					Player.Number);
			}
			else if (Sizing == UE::PlayCheck::EViewportSizing::DrawsToWindow && Options.Resolution.IsSet())
			{
				OutError = FString::Printf(
					TEXT("player %d's viewport draws straight to its window (-game), and fixing its size would resize the window itself, so Resolution cannot be applied -- leave Resolution unset to film the window at its own size, which -ResX/-ResY or r.SetRes set"),
					Player.Number);
			}
			if (!OutError.IsEmpty())
			{
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
				return 0;
			}
		}
	}
	// The realtime path films each player's render target (or presented backbuffer) through its own hardware encoder, and NVENC
	// sessions are a per-system resource shared with every other application. Past the cap the run is refused
	// here, before any recorder starts, rather than degrading to stills when an encoder will not open.
	const int32 RealtimeMaxEncoders = GetPlayCheckRealtimeMaxEncoders();
	if (Options.bRealtime && Players.Num() > RealtimeMaxEncoders)
	{
		OutError = FString::Printf(
			TEXT("Realtime timing films each player through its own encoder (an NVENC session where there is a hardware encoder), and %d players were named but capture.RealtimeMaxEncoders allows %d -- raise capture.RealtimeMaxEncoders if this machine has the sessions to spare (NVIDIA's per-system limit is shared with every other encoder user), film fewer players, or use Fixed timing, which has no such limit"),
			Players.Num(), RealtimeMaxEncoders);
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
		return 0;
	}
	// A custom time step paces the engine in place of the fixed time step a fixed-timestep run sets, so the run is refused
	// rather than filmed at that step's timing.
	if (const UEngineCustomTimeStep* const TimeStep = Options.bFixedTimestep ? GEngine->GetCustomTimeStep() : nullptr)
	{
		OutError = FString::Printf(
			TEXT("WorldTime pacing (Fixed timing) sets the engine's fixed time step, and the custom time step %s paces the engine instead (a Movie Render Queue render, or the project's CustomTimeStepClassName) -- capture once it is gone, or use Realtime pacing"),
			*TimeStep->GetClass()->GetName());
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
		return 0;
	}

	if (!PrepareForNewRun(OutError))
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
		return 0;
	}
	check(State == EPlayCheckBurstState::Idle);
	check(!Tag.IsEmpty());
	// Fixed-timestep and realtime are distinct timing strategies and cannot coexist. Every option
	// parser rejects this combination with a descriptive error before reaching here; this guards the
	// C++ invariant.
	check(!(Options.bRealtime && Options.bFixedTimestep));

	// Sanitize the user-supplied tag (callers pass it through with no validation). Replace each invalid
	// character with '_' rather than asserting, since the tag is user input.
	FString SanitizedTag = Tag;
	for (const TCHAR* InvalidChar = PlayCheckInvalidTagCharacters; *InvalidChar != TEXT('\0'); ++InvalidChar)
	{
		SanitizedTag.ReplaceCharInline(*InvalidChar, TEXT('_'), ESearchCase::CaseSensitive);
	}
	if (SanitizedTag != Tag)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: tag '%ls' contained characters invalid for filenames/format strings; sanitized to '%ls'",
			*Tag, *SanitizedTag);
	}
	// The tag is one directory under Saved/Capture, and ".." would make it the parent instead (and "."
	// the capture root itself), putting the run outside the directory the tools are confined to.
	if (SanitizedTag.Replace(TEXT("."), TEXT("")).IsEmpty())
	{
		OutError = FString::Printf(TEXT("tag '%s' is only dots, which names no directory of its own under Saved/Capture -- pick a tag with a letter or digit in it"), *Tag);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::Begin: refused -- %ls", *OutError);
		return 0;
	}
	// Windows drops a trailing dot or space from a directory name, so the run would land in a directory
	// other than the one every path in its result names.
	if (SanitizedTag.EndsWith(TEXT(".")) || SanitizedTag.EndsWith(TEXT(" ")) || SanitizedTag.StartsWith(TEXT(" ")))
	{
		OutError = FString::Printf(TEXT("tag '%s' starts with a space or ends with a dot or space, which Windows drops from a directory name -- trim it"), *Tag);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::Begin: refused -- %ls", *OutError);
		return 0;
	}

	ActiveTag = SanitizedTag;
	ActiveOptions = Options;
	ActiveTimingModeName = ResolveTimingModeName(ActiveOptions);
	ActiveRunTimestamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));

	// Append an optional label to the run leaf so before/after runs self-describe on disk and never
	// clobber one another. Sanitized the same way as the tag (filename-/format-safe), plus spaces.
	FString RunLeaf = ActiveRunTimestamp;
	if (!Options.Label.IsEmpty())
	{
		FString SanitizedLabel = Options.Label;
		for (const TCHAR* InvalidChar = PlayCheckInvalidTagCharacters; *InvalidChar != TEXT('\0'); ++InvalidChar)
		{
			SanitizedLabel.ReplaceCharInline(*InvalidChar, TEXT('_'), ESearchCase::CaseSensitive);
		}
		SanitizedLabel.ReplaceCharInline(TEXT(' '), TEXT('_'), ESearchCase::CaseSensitive);
		// It ends the run directory's name, where Windows would drop a trailing dot, as for the tag.
		if (SanitizedLabel.EndsWith(TEXT(".")))
		{
			OutError = FString::Printf(TEXT("label '%s' ends with a dot, which Windows drops from a directory name -- trim it"), *Options.Label);
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::Begin: refused -- %ls", *OutError);
			return 0;
		}
		RunLeaf = ActiveRunTimestamp + TEXT("_") + SanitizedLabel;
	}
	// The timestamp has one-second resolution, so a second run with the same tag and label in the same
	// second -- a retry -- would otherwise write over the first run's files, and its poll would count the
	// first run's frames as its own. Two processes sharing Saved can still race between the check and
	// the create.
	const FString TagDirectory = FPaths::ProjectSavedDir() / CaptureRootDirName / SanitizedTag;
	FString UniqueRunLeaf = RunLeaf;
	for (int32 Suffix = 2; IFileManager::Get().DirectoryExists(*(TagDirectory / UniqueRunLeaf)); ++Suffix)
	{
		UniqueRunLeaf = FString::Printf(TEXT("%s-%d"), *RunLeaf, Suffix);
	}
	if (UniqueRunLeaf != RunLeaf)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: %ls already holds a run named %ls, so this one is %ls", *TagDirectory, *RunLeaf, *UniqueRunLeaf);
	}
	ActiveOutputDirectory = TagDirectory / UniqueRunLeaf;
	// Refused here, before anything is engaged: every frame would fail to write and the run would
	// wait in FlushingFrames for files that cannot exist.
	if (!IFileManager::Get().MakeDirectory(*ActiveOutputDirectory, true))
	{
		OutError = FString::Printf(TEXT("could not create the capture directory %s"), *ActiveOutputDirectory);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
		ResetActiveRunState();
		return 0;
	}
	// A run filming several players gives each its own folder, named from the resolved number alone and
	// never from caller text, so nothing a caller passes can steer a client's files elsewhere. One filmed
	// player keeps the run directory itself, the layout every existing reader expects.
	TArray<FString> ClientOutputDirectories;
	for (const FPlayCheckPlayer& Player : Players)
	{
		const FString ClientOutputDirectory = Players.Num() > 1
			? ActiveOutputDirectory / FString::Printf(TEXT("client_%d"), Player.Number)
			: ActiveOutputDirectory;
		if (!IFileManager::Get().MakeDirectory(*ClientOutputDirectory, true))
		{
			OutError = FString::Printf(TEXT("could not create player %d's capture directory %s"), Player.Number, *ClientOutputDirectory);
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::Begin: tag=%ls refused -- %ls", *Tag, *OutError);
			ResetActiveRunState();
			return 0;
		}
		ClientOutputDirectories.Add(ClientOutputDirectory);
	}

	ActiveRunToken = NextRunToken++;
	RequestedFrameCount = 0;
	FramesUntilNextRequest = 0;
	bEndRequested = false;
	// A live capture writes its own frames, so this is the path that DOES stamp them.
	bBackfillRun = false;
	bFixedTimestepEngaged = false;
	bTimeDilationEngaged = false;
	bTimeDilationSetByCapture = false;
	AppliedTimeDilation = 1.0f;
	bTimeDilationObserved = false;
	TimeDilationRestoreOutcome.Reset();
	TimeDilationWorldSettings.Reset();
	AdditionalSlowedWorlds.Reset();
	ReloadedTimeDilationRecord.Reset();
	ReloadedFilmedMp4 = FFilmedMp4Record();
	ReloadedManifestRoot.Reset();
	TimeDilationWorldAtBegin.Reset();
	bRunWorldsRecorded = false;
	SlowedWorldName.Reset();
	FilmingTicksOffExpectedTimeDilation = 0;
	bThrottleOverrideEngaged = false;
	WarmupFramesRemaining = FMath::Max(0, Options.WarmupFrames);
	// A live capture films its own rows with this build's sampling, so it publishes this build's
	// version. Only Postprocess() deviates, and only to republish what it parsed.
	ActiveManifestVersion = CurrentManifestVersion;
	// Inputs a drive injects from here on are this capture's; the window closes when capture ends.
	InputWindowFirstEngineFrame = static_cast<int64>(GFrameCounter);
	InputWindowLastEngineFrame = INDEX_NONE;
	bScreenMessagesSuppressed = false;
	// One record per filmed player, its frames written into the run directory. A run with no live player
	// at all still gets one record, with no world and no viewport, so every per-frame list has a home.
	FilmedClients.Reset();
	PipelineClientIndex = 0;
	CompletedClientResults.Reset();
	MultiClientFailureReason.Reset();
	CrossClientGridAlignment.Reset();
	CrossClientGridEngineFrames.Reset();
	CrossClientGridMomentsWallClock.Reset();
	CrossClientGridSkipReason.Reset();
	RealtimeEncoderFailedPlayers.Reset();
	CrossClientRecord = FPlayCheckCrossClientRecord();
	bCrossClientStageRan = false;
	if (Players.IsEmpty())
	{
		FPlayCheckFilmedClient& FilmedClient = FilmedClients.AddDefaulted_GetRef();
		FilmedClient.OutputDirectory = ActiveOutputDirectory;
	}
	// Listening starts here, before anything the run engages, so a warning about the run's own setup (a viewport
	// that would not take its size, a clamped dilation, a world with no viewport) is counted with the gameplay's.
	RunLogErrorCount = 0;
	RunLogWarningCount = 0;
	RunLogScriptErrorCount = 0;
	RunLogTopMessages.Reset();
	RunLog = MakeUnique<UE::PlayCheckScene::FLogTally>();
	const TOptional<FIntPoint> WantedViewportSize = ActiveOptions.GetWantedViewportSize();
	// What the frames will be read from; each screenshot read back confirms it. A Realtime recorder films the presented
	// window with bShowUI and the viewport's render target without it.
	const TCHAR* const InitialFrameSource = ActiveOptions.bShowUI
		? PlayCheckFrameSourceOnScreen
		: PlayCheckFrameSourceRenderTarget;
	bool bAnyRenderSizeChanged = false;
	for (int32 PlayerIndex = 0; PlayerIndex < Players.Num(); ++PlayerIndex)
	{
		const FPlayCheckPlayer& Player = Players[PlayerIndex];
		FPlayCheckFilmedClient& FilmedClient = FilmedClients.AddDefaulted_GetRef();
		FilmedClient.Player = Player;
		FilmedClient.PlayerRef = UE::PlayCheck::MakePlayerRef(Player);
		FilmedClient.OutputDirectory = ClientOutputDirectories[PlayerIndex];
		if (Player.HasViewport())
		{
			// Applied before the size is read, so ViewportSize is the size the game renders at while it is filmed.
			if (WantedViewportSize.IsSet())
			{
				const UE::PlayCheck::EViewportSizing Sizing = UE::PlayCheck::ClassifyViewportSizing(*Player.ViewportClient);
				if (Sizing == UE::PlayCheck::EViewportSizing::Sizable)
				{
					FilmedClient.SizeOverride = MakeUnique<UE::PlayCheck::FViewportSizeOverride>(
						*Player.ViewportClient, WantedViewportSize.GetValue(), Player.Number);
					if (FilmedClient.SizeOverride->IsApplied())
					{
						FilmedClient.Resolution = WantedViewportSize;
						bAnyRenderSizeChanged |= FilmedClient.SizeOverride->ChangedRenderSize();
					}
					else
					{
						// It logged why; the client is filmed at its own size, and its records say so.
						FilmedClient.SizeOverride.Reset();
					}
				}
				else
				{
					// Begin refused an explicit Resolution here, and a viewport with no scene viewport, above.
					check(Sizing == UE::PlayCheck::EViewportSizing::DrawsToWindow && !ActiveOptions.Resolution.IsSet());
					const FIntPoint WindowSize = Player.ViewportClient->Viewport->GetSizeXY();
					UE_LOGF(LogPlayCheck, Display,
						"FPlayCheckBurstManager: player %d's viewport draws straight to its window (-game), so it is never resized: this capture films its own %dx%d -- -ResX/-ResY or r.SetRes size it (token %llu)",
						Player.Number, WindowSize.X, WindowSize.Y, ActiveRunToken);
				}
			}
			const FViewport* const PlayerViewport = Player.ViewportClient->Viewport;
			FilmedClient.Viewport = PlayerViewport;
			FilmedClient.ViewportSize = PlayerViewport->GetSizeXY();
			FilmedClient.FrameSource = InitialFrameSource;
		}
		// The shot already armed is this run's start state; OnCameraShotEnded takes up the ends from here on.
		if (const UPlayCheckCameraDirectorSubsystem* const CameraDirector = FindFilmedCameraDirector(FilmedClient))
		{
			FilmedClient.ShotAtBegin = CameraDirector->GetArmedShotProgress();
		}
	}
	// A resized viewport's temporal history is the old size's, so the first frames at the new one are discarded. The
	// recorder's warm-up and the manifest's warmup_frames read ActiveOptions, so both report what was used.
	if (bAnyRenderSizeChanged && ActiveOptions.WarmupFrames < MinWarmupFramesAfterResize)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: a filmed viewport changed its render size for this capture, so warm-up is raised from %d to %d frames while its temporal history settles (token %llu)",
			ActiveOptions.WarmupFrames, MinWarmupFramesAfterResize, ActiveRunToken);
		ActiveOptions.WarmupFrames = MinWarmupFramesAfterResize;
		WarmupFramesRemaining = ActiveOptions.WarmupFrames;
	}
	// Lumen converges over hundreds of frames after new content appears (UE::PlayCheck::LightingSettle), so the warm-up
	// waits for it before frame 0. Every settle while the run films changes the filmed worlds' lighting, so the run
	// records them whatever settle_lighting says (that option only decides whether the run requests settles of its own),
	// and the frame_timings[] rows rendered under one say so.
	LightingSettleWindows.Reset();
	WarmupHoldStartSeconds = 0.0;
	bLightingSettleWarned = false;
	bLightingRecipeSuppressedAtEnd = false;
	LightingSettleHandle = UE::PlayCheck::LightingSettle::OnSettle().AddRaw(this, &FPlayCheckBurstManager::OnLightingSettle);
	LightingSettleEndedHandle = UE::PlayCheck::LightingSettle::OnSettleEnded().AddRaw(this, &FPlayCheckBurstManager::OnLightingSettleEnded);
	if (ActiveOptions.bSettleLighting)
	{
		// A Realtime recorder instead starts recording where the settle ends (see its FirstFrameCounter).
		const int32 SettleFrames = UE::PlayCheck::LightingSettle::SettleFrames + UE::PlayCheck::LightingSettle::HistoryFrames;
		if (!ActiveOptions.bRealtime && ActiveOptions.WarmupFrames < SettleFrames)
		{
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: settle_lighting raises warm-up from %d to %d frames so frame 0 is filmed with settled lighting (token %llu)",
				ActiveOptions.WarmupFrames, SettleFrames, ActiveRunToken);
			ActiveOptions.WarmupFrames = SettleFrames;
			WarmupFramesRemaining = ActiveOptions.WarmupFrames;
		}
		LightingLevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddRaw(this, &FPlayCheckBurstManager::OnLevelAddedToWorld);
		TArray<const UWorld*> FilmedWorlds;
		for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			if (const UWorld* const FilmedWorld = FilmedClient.Player.World.Get())
			{
				FilmedWorlds.AddUnique(FilmedWorld);
			}
		}
		// A settle already running restarts as this one.
		UE::PlayCheck::LightingSettle::Request(TEXT("capture_start"), FilmedWorlds);
	}
	// A settle already running (a StartSession finishing, a client just out of Headless) was announced before this run
	// listened, so unless capture_start took it over it is recorded from now until it ends.
	if (const FString* const ActiveReason = UE::PlayCheck::LightingSettle::GetActiveReason(); ActiveReason != nullptr && LightingSettleWindows.IsEmpty())
	{
		OnLightingSettle(*ActiveReason, static_cast<int64>(GFrameCounter));
	}
	PlayersAtBegin = UE::PlayCheck::ListLivePlayers();
	SessionPlaySettingsAtBegin = RecordSessionPlaySettings();
	bStampPassDone = false;
	StampedCount = 0;
	StampWaitTickCount = 0;
	bSheetsComposed = false;
	InputBurnIn.Reset();
	bInputBurnInDecided = false;
	bInputBurnInNoRendererLogged = false;
	ResetComposedSheets();
	Mp4StatusDuringRun.Reset();
	bMp4EncodeAttempted = false;
	Mp4ErrorDuringRun.Reset();
	Mp4NoteDuringRun.Reset();
	ResolvedPlaybackFpsRequested = 0;
	ResolvedPlaybackFpsUsed = 0;
	State = EPlayCheckBurstState::Capturing;

	const FString ResolutionDescription = WantedViewportSize.IsSet()
		? FString::Printf(TEXT("%dx%d"), WantedViewportSize.GetValue().X, WantedViewportSize.GetValue().Y)
		: FString(ActiveOptions.bShowUI ? TEXT("on_screen") : TEXT("native"));
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: Begin tag=%ls token=%llu dir=%ls timing_mode=%ls resolution=%ls slomo=%.4f interval=%d sheet_grid=%dx%d tile=%dx%d playback_fps_req=%d stop_after_frames=%d warmup_frames=%d",
		*ActiveTag, ActiveRunToken, *ActiveOutputDirectory, *ActiveTimingModeName, *ResolutionDescription,
		ActiveOptions.SlomoFactor, ActiveOptions.IntervalRenderFrames,
		ActiveOptions.SheetGridCols, ActiveOptions.SheetGridRows,
		ActiveOptions.TileWidth, ActiveOptions.TileHeight,
		ActiveOptions.PlaybackFpsRequested, ActiveOptions.StopAfterFrames, ActiveOptions.WarmupFrames);
	if (ActiveOptions.bDeprecatedTiming)
	{
		// Display: a warning would count against the run in its log_summary.
		const FString Pacing = ActiveOptions.bFixedTimestep ? FString::Printf(TEXT("pacing=worldtime fps=%d"), ActiveOptions.FixedFps)
			: ActiveOptions.bRealtime ? FString::Printf(TEXT("pacing=realtime fps=%d"), ActiveOptions.RecordFps)
			: FString(TEXT("pacing=realtime, and the game's own time dilation in place of slomo"));
		UE_LOGF(LogPlayCheck, Display, "FPlayCheckBurstManager: timing=%ls is deprecated -- set %ls", *ActiveTimingModeName, *Pacing);
	}

	// A viewport given Resolution films at it. One filmed at its own size films small when it is small -- an off-screen
	// editor keeps its level viewport small -- and nothing else says so; the remedy depends on why it is filmed as it is.
	// A floating PIE window was sized by its rect or its user, so it is only noted.
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Viewport == nullptr || FilmedClient.SizeOverride.IsValid()
			|| (FilmedClient.ViewportSize.X >= SmallViewportWarningWidth && FilmedClient.ViewportSize.Y >= SmallViewportWarningHeight))
		{
			continue;
		}
		bool bInEditor = false;
		bool bFloatingWindow = false;
#if WITH_EDITOR
		bInEditor = GEditor != nullptr;
		bFloatingWindow = bInEditor && FPlayCheckModule::GetSessionControl().FindFloatingWindow(FilmedClient.Player).IsValid();
#endif
		// A Viewport was only recorded for a player with a live viewport client, this same tick.
		const bool bDrawsToWindow =
			UE::PlayCheck::ClassifyViewportSizing(*FilmedClient.Player.ViewportClient) == UE::PlayCheck::EViewportSizing::DrawsToWindow;
		// Otherwise it was given Resolution 0,0: with Resolution unset and bShowUI off every sizable viewport has an override.
		const TCHAR* const Remedy = bDrawsToWindow
			? TEXT("the game window's size sets it (-ResX and -ResY, or r.SetRes)")
			: ActiveOptions.bShowUI
				? TEXT("leave bShowUI off to film at Resolution (1920x1080 by default)")
				: TEXT("leave Resolution unset to film at 1920x1080, or pass a larger one");
		if (bFloatingWindow)
		{
			UE_LOGF(LogPlayCheck, Display,
				"FPlayCheckBurstManager: player %d's viewport is %dx%d, smaller than %dx%d, so this capture films its floating window at that size -- a StartSession or ArrangeWindows window rect sets the size, or %ls (token %llu)",
				FilmedClient.Player.Number, FilmedClient.ViewportSize.X, FilmedClient.ViewportSize.Y,
				SmallViewportWarningWidth, SmallViewportWarningHeight, Remedy, ActiveRunToken);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: player %d's viewport is %dx%d, smaller than %dx%d%ls, so this capture films at that size, where small text and HUD art may not read -- %ls (token %llu)",
				FilmedClient.Player.Number, FilmedClient.ViewportSize.X, FilmedClient.ViewportSize.Y,
				SmallViewportWarningWidth, SmallViewportWarningHeight,
				bInEditor ? TEXT(" (it plays in a level editor viewport, which an off-screen editor keeps small)") : TEXT(""),
				Remedy, ActiveRunToken);
		}
	}

	// Lift the editor's and Slate's throttles and the frame-rate limits in PlayCheckFrameLimitCVars for the
	// duration of the capture, in every timing mode. A
	// backgrounded editor otherwise drops to a few FPS, and a frame cap, vsync, smoothing or the editor's
	// 120 Hz ceiling pace a Dilation or Realtime run below what the machine can render: the realtime
	// path's clip runs choppy and short of frames, and every run takes longer. RestoreThrottleIfEngaged()
	// hands each one back. No user setting is written.
	//
	// The cvars are overridden at SetByTemp under PlayCheck's own tag, and the restore unsets that tag:
	// it outranks every source but the console, and unsetting hands each variable back to whichever
	// source set it before, at that source's priority, where writing the old value back would leave it
	// owned by code.
	FrameLimitCVarSummary.Reset();
	FrameLimitDriftWarnedMask = 0;
	FrameLimitConsoleHeldMask = 0;
	FrameLimitsHeldByConsole.Reset();
	FrameLimitPriorTempMask = 0;
	FrameLimitPriorValues.Reset();
	FrameLimitPriorValues.SetNum(UE_ARRAY_COUNT(PlayCheckFrameLimitCVars));
	for (int32 LimitIndex = 0; LimitIndex < UE_ARRAY_COUNT(PlayCheckFrameLimitCVars); ++LimitIndex)
	{
		const FPlayCheckFrameLimitCVar& Limit = PlayCheckFrameLimitCVars[LimitIndex];
		// r.VSyncEditor is registered only in editor builds, so an editor-less build has nothing to lift.
		IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(Limit.Name);
		if (CVar == nullptr)
		{
			continue;
		}
		if ((CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByTemp)
		{
			FrameLimitPriorTempMask |= 1u << LimitIndex;
		}
		FrameLimitPriorValues[LimitIndex] = CVar->GetString();
		// The console outranks the override, so a set would only be refused and logged.
		const bool bHeldByConsole = (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
		if (!bHeldByConsole)
		{
			CVar->Set(Limit.Value, ECVF_SetByTemp, ThrottleCVarTag);
		}
		FrameLimitCVarSummary += FString::Printf(TEXT(" %s=%s->%s"), Limit.Name, *FrameLimitPriorValues[LimitIndex], *CVar->GetString());
		if (bHeldByConsole && CVar->GetFloat() != FCString::Atof(Limit.Value))
		{
			FrameLimitConsoleHeldMask |= 1u << LimitIndex;
			FrameLimitsHeldByConsole.Add(FString::Printf(TEXT("%s=%s"), Limit.Name, *CVar->GetString()));
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %ls=%ls is held at console priority, so the capture cannot set it to %ls -- the run films under that limit",
				Limit.Name, *CVar->GetString(), Limit.Value);
		}
	}
#if WITH_EDITOR
	// Opts the editor out of its background throttle, and of the 3 FPS it drops to when every one of its
	// windows is minimized, ahead of the user's settings. A -game process runs without GEditor.
	if (GEditor != nullptr)
	{
		EditorThrottleOptOutHandle = GEditor->ShouldDisableCPUThrottlingDelegates.Add_GetRef(
			UEditorEngine::FShouldDisableCPUThrottling::CreateLambda([]() { return true; })).GetHandle();
	}
#endif
	// Slate's responsive mode otherwise stops PIE worlds ticking while the mouse is over an editor window.
	FSlateThrottleManager::Get().DisableThrottle(true);
	bThrottleOverrideEngaged = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: lifted throttling and frame-rate limits for capture (editor_opt_out=%d;%ls)",
		EditorThrottleOptOutHandle.IsValid() ? 1 : 0, *FrameLimitCVarSummary);

	// The worlds this run films, recorded so a teardown can tell this run's worlds from any other. On the
	// screenshot path every filmed world's time dilation is observed, and the first filmed client's authority
	// is the run's own slowed world below; the realtime path observes and slows nothing.
	UWorld* const CaptureWorld = FilmedClients[0].Player.World.Get();
	TimeDilationWorldAtBegin = CaptureWorld;
	bRunWorldsRecorded = CaptureWorld != nullptr;
	if (!bRunWorldsRecorded)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: token=%llu begins with no PIE or -game world to film, so the teardown of any play world will abort it",
			ActiveRunToken);
	}
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Player.World.IsValid())
		{
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: token=%llu films %ls into %ls",
				ActiveRunToken, *UE::PlayCheck::DescribePlayer(FilmedClient.Player), *FilmedClient.OutputDirectory);
		}
		if (FilmedClient.Player.World.IsValid() && FilmedClient.Viewport == nullptr)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: token=%llu films world '%ls', which has no game viewport (a dedicated server, or a client still joining) -- no frame of it can be drawn, and a run left with none fails as no_frames_delivered",
				ActiveRunToken, *DescribeWorld(FilmedClient.Player.World.Get()));
		}
	}

	bGpuRecorderRun = !ActiveOptions.bRealtime && CVarPlayCheckGpuRecorder.GetValueOnGameThread() != 0;

	// Realtime path: the recorders film each viewport's render target as it renders, or with bShowUI the presented window
	// off the present hook; no slomo, no FScreenshotRequest.
	if (ActiveOptions.bRealtime)
	{
		// On this path a frame's identity is minted on the game thread an unbounded and variable number of presents
		// after the pixels were captured, so nothing is read at minting. Each still carries the engine frame its
		// present showed instead, and is given the clocks and camera read on the game thread for that frame (see
		// Tick and StopRealtimeRecorder), so its frame_timings[] row describes its own pixels as on the other paths.

		FPlayCheckRealtimeRecordOptions RecorderOptions;
		RecorderOptions.RecordFps = FMath::Max(1, ActiveOptions.RecordFps);
		RecorderOptions.FrameSchedule = MakeShared<FPlayCheckRealtimeFrameSchedule>(RecorderOptions.RecordFps);
		RecorderOptions.BitrateKbps = FMath::Max(1000, ActiveOptions.BitrateKbps);
		RecorderOptions.SampleEveryEncodedFrames = FMath::Max(1, ActiveOptions.SampleEveryEncodedFrames);
		RecorderOptions.WarmupFrames = FMath::Max(0, ActiveOptions.WarmupFrames);
		RecorderOptions.bFilmRenderTarget = !ActiveOptions.bShowUI;
		bRealtimeStillsFromMp4 = TakesRealtimeStillsFromMp4(ActiveOptions.Stills);
		RecorderOptions.bSampleStills = !bRealtimeStillsFromMp4 && ActiveOptions.Stills != EPlayCheckBurstStills::None;
		Mp4CodecLabelOverride = TEXT("nvenc_h264");

		// One recorder per filmed client, each on its own game viewport's window and writing its stills and mp4
		// into that client's folder. A level-viewport client's window is the main editor window, and the
		// recorder crops it to the viewport widget. Each is made before any starts, so the live input display
		// times this tick's events on its frames from the first.
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			FilmedClient.Recorder = MakeUnique<FPlayCheckRealtimeRecorder>();
		}

		// The live input display this run shows (forced on by input_burn_in, or for a drive that has only just started) is
		// added now, before any recorder starts, and a display fading out is made opaque again. Every recorder skips the
		// presents before the last Deck not yet surely presented opaque is, so each clip and its first still open on the
		// Deck rather than gaining it a few frames in, and every recorder leaves out the same engine frames for it.
		FPlayCheckInputDisplay& InputDisplay = FPlayCheckModule::GetInputDisplay();
		InputDisplay.Tick();
		for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			const TOptional<uint64> FirstFrameWithDeck = InputDisplay.FindFirstOpaqueFrame(FilmedClient.Player.Number);
			if (FirstFrameWithDeck.IsSet() && FirstFrameWithDeck.GetValue() > GFrameCounter)
			{
				RecorderOptions.FirstFrameCounter = FMath::Max(RecorderOptions.FirstFrameCounter, FirstFrameWithDeck.GetValue());
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckBurstManager: token=%llu player %d's input display was shown or made opaque just before it began -- the recordings start no earlier than engine frame %llu, the first drawn with it",
					ActiveRunToken, FilmedClient.Player.Number, FirstFrameWithDeck.GetValue());
			}
		}
		// A recorder cannot be held for the settle Begin requested, so it starts where that settle ends when every world
		// renders each frame (the end is the frame after its last); a frame it saves under a longer one is flagged.
		if (ActiveOptions.bSettleLighting && UE::PlayCheck::LightingSettle::IsActive())
		{
			RecorderOptions.FirstFrameCounter = FMath::Max(RecorderOptions.FirstFrameCounter,
				GFrameCounter + UE::PlayCheck::LightingSettle::SettleFrames + UE::PlayCheck::LightingSettle::HistoryFrames + 1);
		}

		bool bAnyRenderTargetRecorder = false;
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			const bool bStarted = FilmedClient.Recorder->Start(FilmedClient.Player.ViewportClient.Get(), FilmedClient.OutputDirectory,
				ActiveTag, ActiveRunTimestamp, RecorderOptions);
			if (!bStarted)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: realtime recorder for player %d failed to start (%ls) -- it will deliver no frames",
					FilmedClient.Player.Number, RecorderOptions.bFilmRenderTarget ? TEXT("no viewport to record?") : TEXT("no PIE window?"));
				FilmedClient.Recorder.Reset();
				FilmedClient.RealtimeMp4Status = TEXT("skipped:no_encoder");
				FilmedClient.RealtimeMp4Error = FString::Printf(TEXT("the realtime recorder for player %d could not start: its game viewport has no %s to record"),
					FilmedClient.Player.Number, RecorderOptions.bFilmRenderTarget ? TEXT("viewport") : TEXT("window"));
				FilmedClient.RealtimeNoFootageCause = FString::Printf(TEXT("its recorder could not start: its game viewport has no %s to record"),
					RecorderOptions.bFilmRenderTarget ? TEXT("viewport") : TEXT("window or viewport widget"));
			}
			else
			{
				FilmedClient.FrameSource = RecorderOptions.bFilmRenderTarget ? PlayCheckFrameSourceRenderTarget : PlayCheckFrameSourceOnScreen;
				// The display was ticked above, so the first frame kept already carries the Deck.
				FilmedClient.Recorder->UpdateDeck(InputDisplay.FindShownDeck(FilmedClient.Player.Number));
				bAnyRenderTargetRecorder |= RecorderOptions.bFilmRenderTarget;
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckBurstManager: realtime recorder started for player %d (source=%ls fps=%d bitrate=%dkbps sample_every=%d warmup=%d) into %ls",
					FilmedClient.Player.Number, *FilmedClient.FrameSource, RecorderOptions.RecordFps, RecorderOptions.BitrateKbps,
					RecorderOptions.SampleEveryEncodedFrames, RecorderOptions.WarmupFrames, *FilmedClient.OutputDirectory);
			}
		}
		// Engine on-screen messages are drawn into the very canvas a render target holds, so they are off until the recorders
		// stop (FlushingFrames), or the run is aborted or reset.
		if (bAnyRenderTargetRecorder)
		{
			SuppressScreenMessagesForDueFrame();
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: token=%llu engine on-screen messages are off while the Realtime recorders film render targets",
				ActiveRunToken);
		}
		return ActiveRunToken;
	}

	if (bGpuRecorderRun)
	{
		// One paced recorder per client. It encodes each due frame as it is drawn, at the time Tick stamps on it, so no
		// frame of the run waits for a PNG. A Dilation run that asked for no playback rate shows each frame at the wall
		// clock it fell due at, on a 30 fps mp4 clock.
		RecorderFps = IsPlayCheckRecorderEvenlyTimed(ActiveOptions) ? ComputePlaybackFps() : 30;
		FPlayCheckRealtimeRecordOptions RecorderOptions;
		RecorderOptions.bPaced = true;
		RecorderOptions.RecordFps = RecorderFps;
		RecorderOptions.BitrateKbps = FMath::Max(1000, ActiveOptions.BitrateKbps);
		RecorderOptions.bFilmRenderTarget = !ActiveOptions.bShowUI || !FSlateApplication::IsInitialized();
		RecorderOptions.bSampleStills = false;
		Mp4CodecLabelOverride = TEXT("nvenc_h264");
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			FilmedClient.bRecorderRows = true;
			// A world with no game viewport draws no frame to record, as warned above.
			if (FilmedClient.Viewport == nullptr)
			{
				continue;
			}
			FilmedClient.Recorder = MakeUnique<FPlayCheckRealtimeRecorder>();
			if (FilmedClient.Recorder->Start(FilmedClient.Player.ViewportClient.Get(), FilmedClient.OutputDirectory, ActiveTag, ActiveRunTimestamp,
				RecorderOptions))
			{
				FilmedClient.FrameSource = RecorderOptions.bFilmRenderTarget ? PlayCheckFrameSourceRenderTarget : PlayCheckFrameSourceOnScreen;
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckBurstManager: recorder started for player %d (source=%ls mp4 clock=%d fps bitrate=%dkbps stills=%ls) into %ls",
					FilmedClient.Player.Number, *FilmedClient.FrameSource, RecorderOptions.RecordFps, RecorderOptions.BitrateKbps,
					GetPlayCheckStillsName(ActiveOptions.Stills), *FilmedClient.OutputDirectory);
				continue;
			}
			const TCHAR* const Source = RecorderOptions.bFilmRenderTarget ? TEXT("viewport") : TEXT("window or viewport widget");
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: recorder for player %d failed to start (its game viewport has no %ls to record) -- it will deliver no frames",
				FilmedClient.Player.Number, Source);
			FilmedClient.Recorder.Reset();
			FilmedClient.RealtimeMp4Status = TEXT("skipped:no_encoder");
			FilmedClient.RealtimeMp4Error = FString::Printf(TEXT("the recorder for player %d could not start: its game viewport has no %s to record"),
				FilmedClient.Player.Number, Source);
			FilmedClient.RealtimeNoFootageCause = FString::Printf(TEXT("its recorder could not start: its game viewport has no %s to record"), Source);
		}
	}
	// Show-UI frames are read from each filmed window's own present (OnViewportRenderedCaptureFrame); a -game process
	// without Slate reads the render target instead.
	if (ActiveOptions.bShowUI && FSlateApplication::IsInitialized() && !bGpuRecorderRun)
	{
		FrameReader = MakeUnique<FPlayCheckWindowFrameReader>();
		const bool bReaderStarted = FrameReader->Start();
		check(bReaderStarted);
	}
	bUnconvertedReadbackFormatWarned = false;
	// One ring per client, so a window that stops presenting holds up only its own frames.
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		// A recorder reads its own frames back.
		if (FilmedClient.bRecorderRows)
		{
			continue;
		}
		FPlayCheckReadbackRingConfig RingConfig;
		RingConfig.Name = *FString::Printf(TEXT("PlayCheckFrame_P%d"), FilmedClient.Player.Number);
		FilmedClient.FrameRing = FPlayCheckReadbackRing::Create(RingConfig);
	}

	// The world whose dilation every screenshot-path run observes, and a Dilation run slows. A game
	// can run its own dilation under any timing mode, so the manifest records what the frames were
	// filmed at whether or not this capture sets it.
	UWorld* const TimeDilationWorld = UE::PlayCheck::ResolveTimeDilationWorld(CaptureWorld);
	TimeDilationWorldAtBegin = TimeDilationWorld;
	const int32 PlayWorldCount = PlayersAtBegin.Num();
	if (PlayWorldCount > 1)
	{
		const bool bSlows = !ActiveOptions.bFixedTimestep && ActiveOptions.SlomoFactor != 1.0f;
		TArray<FString> FilmedWorldDescriptions;
		for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			FilmedWorldDescriptions.Add(FString::Printf(TEXT("'%s' (player %d, viewport %p)"),
				*DescribeWorld(FilmedClient.Player.World.Get()), FilmedClient.Player.Number, FilmedClient.Viewport));
		}
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: %d play worlds are live -- this capture films and clocks %ls, taking each frame only from its player's own viewport%ls",
			PlayWorldCount, *FString::Join(FilmedWorldDescriptions, TEXT(", ")),
			bSlows
				? *FString::Printf(TEXT(", and slows every authority and client world, starting with '%s', whose time dilation governs '%s'"),
					*DescribeWorld(TimeDilationWorld), *DescribeWorld(CaptureWorld))
				: TEXT(""));
	}
	if (TimeDilationWorld != nullptr)
	{
		AWorldSettings* const WorldSettings = TimeDilationWorld->GetWorldSettings();
		check(WorldSettings);
		TimeDilationWorldSettings = WorldSettings;
		SlowedWorldName = DescribeWorld(TimeDilationWorld);
		PriorTimeDilation = WorldSettings->TimeDilation;
		bTimeDilationObserved = true;
		TimeDilationRestoreOutcome = TEXT("not_set_by_capture");
		// Every filmed client observes its OWN world, the one its pixels show, against the world whose
		// dilation governs it, so each manifest describes what its own frames ran at. The first client's
		// governing world is TimeDilationWorld itself.
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			// ResolveTimeDilationWorld returns a world only when the first client has one, and every client of a
			// run filming several was resolved with one.
			UWorld* const FilmedWorld = FilmedClient.Player.World.Get();
			check(FilmedWorld);
			AWorldSettings* const FilmedSettings = FilmedWorld->GetWorldSettings();
			check(FilmedSettings);
			UWorld* const ClientTimeDilationWorld = UE::PlayCheck::ResolveTimeDilationWorld(FilmedWorld);
			check(ClientTimeDilationWorld);
			const AWorldSettings* const ClientTimeDilationSettings = ClientTimeDilationWorld->GetWorldSettings();
			check(ClientTimeDilationSettings);
			FilmedClient.FilmedWorldSettings = FilmedSettings;
			FilmedClient.FilmedWorldName = DescribeWorld(FilmedWorld);
			FilmedClient.TimeDilationWorld = ClientTimeDilationWorld;
			FilmedClient.SlowedWorldName = DescribeWorld(ClientTimeDilationWorld);
			FilmedClient.TimeDilationFoundAtBegin = ClientTimeDilationSettings->TimeDilation;
			FilmedClient.ObservedTimeDilationMin = FilmedSettings->TimeDilation;
			FilmedClient.ObservedTimeDilationMax = FilmedSettings->TimeDilation;
		}
	}

	// Fixed-timestep path: advance the sim by exactly 1/FixedFps per frame. Capture the prior
	// engine-global state so the restore is exact, then engage. No slomo in this mode. Restore is
	// driven by RestoreFixedTimestepIfEngaged() on every exit path.
	if (ActiveOptions.bFixedTimestep)
	{
		const int32 ClampedFixedFps = FMath::Max(1, ActiveOptions.FixedFps);
		bPriorUseFixedTimeStep = FApp::UseFixedTimeStep();
		PriorFixedDeltaTime = FApp::GetFixedDeltaTime();
		const double FixedDeltaSeconds = 1.0 / static_cast<double>(ClampedFixedFps);
		FApp::SetUseFixedTimeStep(true);
		FApp::SetFixedDeltaTime(FixedDeltaSeconds);
		bFixedTimestepEngaged = true;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: engaged fixed timestep fps=%d (dt=%.6fs); prior use_fixed=%d prior_dt=%.6fs",
			ClampedFixedFps, FixedDeltaSeconds, bPriorUseFixedTimeStep ? 1 : 0, PriorFixedDeltaTime);
	}
	else if (ActiveOptions.SlomoFactor != 1.0f)
	{
		// Set on the world settings directly, as UCheatManager::Slomo does (CheatManager.cpp:300).
		// `slomo` is a cheat that only a player controller's cheat manager handles: handed to
		// GEngine->Exec it came back handled=0 and the world ran at full speed -- a slomo=0.25 capture
		// measured 4.21 world seconds over 4.21 wall seconds.
		//
		// ABSOLUTE, not relative: slomo=0.25 runs the world at 0.25 whatever dilation the game had
		// set, and the default slomo=1 never touches it at all.
		if (TimeDilationWorld != nullptr)
		{
			AWorldSettings* const WorldSettings = TimeDilationWorldSettings.Get();
			check(WorldSettings);
			AppliedTimeDilation = WorldSettings->SetTimeDilation(ActiveOptions.SlomoFactor);
			bTimeDilationEngaged = true;
			bTimeDilationSetByCapture = true;
			TArray<FString> FilmedWorldNames;
			for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
			{
				FilmedWorldNames.Add(FilmedClient.FilmedWorldName);
			}
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: applied time dilation %.4f (requested slomo=%.4f, prior %.4f) to world %ls; filming world(s) %ls",
				AppliedTimeDilation, ActiveOptions.SlomoFactor, PriorTimeDilation, *SlowedWorldName, *FString::Join(FilmedWorldNames, TEXT(", ")));
			if (TimeDilationWorld->GetNetMode() == NM_Client)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: world %ls is a network client with no server in this process, so slomo=%.4f was written onto its replicated TimeDilation locally -- the server never sees it and its next change overwrites it; manifest.json's time_dilation records what the filmed frames ran at",
					*SlowedWorldName, AppliedTimeDilation);
			}
			if (!FMath::IsNearlyEqual(PriorTimeDilation, 1.0f))
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: slomo is absolute -- the world was running its own time dilation %.4f, which this capture replaces with %.4f for the run rather than multiplying it (%.4f), so a seconds window films %.4f world seconds per wall second",
					PriorTimeDilation, AppliedTimeDilation, PriorTimeDilation * ActiveOptions.SlomoFactor,
					AppliedTimeDilation);
			}
			if (!FMath::IsNearlyEqual(AppliedTimeDilation, ActiveOptions.SlomoFactor))
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: the world clamped slomo=%.4f to %.4f (its Min/MaxGlobalTimeDilation) -- manifest.json's time_dilation.applied records the %.4f that ran",
					ActiveOptions.SlomoFactor, AppliedTimeDilation, AppliedTimeDilation);
			}

			// Every other authority in the session is slowed too, each recorded and restored the same
			// ownership-checked way: a second dedicated server, or every other standalone player's world.
			// One process ticks every PIE world on one engine frame, so slowing only the filmed client's
			// authority would film worlds running at different speeds side by side.
			//
			// Then every in-process client world, locally, on this same tick. A client otherwise runs at its
			// old dilation until the server's replicated TimeDilation reaches it, and that is not one net
			// update: measured on a dedicated server + 2 clients session, the filmed client ran 17 filming
			// ticks (about 1.5 s) at 1.0 after the server was slowed, so the head of every Dilation capture
			// of a client was filmed at full speed. The value written is the one the server replicates, so the
			// replication that follows changes nothing.
			TArray<UWorld*> WorldsToSlow = UE::PlayCheck::ResolveAuthorityWorlds();
			for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
			{
				if (LivePlayer.NetMode == NM_Client)
				{
					WorldsToSlow.AddUnique(LivePlayer.World.Get());
				}
			}
			for (UWorld* const WorldToSlow : WorldsToSlow)
			{
				if (WorldToSlow == TimeDilationWorld)
				{
					continue;
				}
				AWorldSettings* const SlowedSettings = WorldToSlow->GetWorldSettings();
				check(SlowedSettings);
				FPlayCheckAdditionalSlowedWorld& SlowedWorld = AdditionalSlowedWorlds.AddDefaulted_GetRef();
				SlowedWorld.World = WorldToSlow;
				SlowedWorld.WorldSettings = SlowedSettings;
				SlowedWorld.WorldName = DescribeWorld(WorldToSlow);
				SlowedWorld.bClientWorld = WorldToSlow->GetNetMode() == NM_Client;
				SlowedWorld.PriorTimeDilation = SlowedSettings->TimeDilation;
				SlowedWorld.AppliedTimeDilation = SlowedSettings->SetTimeDilation(ActiveOptions.SlomoFactor);
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckBurstManager: applied time dilation %.4f (prior %.4f) to %ls world %ls too, so every player films at one speed from the first frame",
					SlowedWorld.AppliedTimeDilation, SlowedWorld.PriorTimeDilation,
					SlowedWorld.bClientWorld ? TEXT("client") : TEXT("authority"), *SlowedWorld.WorldName);
			}
			// Which slowed world governs each filmed client, and what each filmed world holds now: the applied
			// value, since every filmed world is one of the worlds just slowed. A standalone player filmed
			// beside another is governed by its own world, one of the others.
			for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
			{
				const UWorld* const ClientTimeDilationWorld = FilmedClient.TimeDilationWorld.Get();
				check(ClientTimeDilationWorld);
				if (ClientTimeDilationWorld != TimeDilationWorld)
				{
					FilmedClient.GoverningSlowedWorldIndex = AdditionalSlowedWorlds.IndexOfByPredicate(
						[ClientTimeDilationWorld](const FPlayCheckAdditionalSlowedWorld& SlowedWorld)
						{
							return SlowedWorld.World.Get() == ClientTimeDilationWorld;
						});
					// Every authority and every client world was slowed above, and the world governing a client is one
					// or the other.
					check(FilmedClient.GoverningSlowedWorldIndex != INDEX_NONE);
				}
				const AWorldSettings* const FilmedSettings = FilmedClient.FilmedWorldSettings.Get();
				check(FilmedSettings);
				FilmedClient.ObservedTimeDilationMin = FilmedSettings->TimeDilation;
				FilmedClient.ObservedTimeDilationMax = FilmedSettings->TimeDilation;
			}
		}
		else
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: no PIE or -game world to slow -- slomo=%.4f is not applied and the capture runs at normal speed",
				ActiveOptions.SlomoFactor);
		}
	}

	return ActiveRunToken;
}

// Read a three-number JSON array -- a camera location or rotation triplet -- out of one
// frame_timings[] entry. False for a null, a short array or a non-numeric element, which is how the
// reloader below tells a real reading from the "nothing was recorded" form.
static bool TryReadManifestNumberTriplet(const TSharedPtr<FJsonObject>& Entry,
	const FString& FieldName, double& OutFirst, double& OutSecond, double& OutThird)
{
	const TArray<TSharedPtr<FJsonValue>>* ValuesPtr = nullptr;
	if (!Entry->TryGetArrayField(FieldName, ValuesPtr) || ValuesPtr->Num() != 3)
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>& Values = *ValuesPtr;
	return Values[0].IsValid() && Values[0]->TryGetNumber(OutFirst)
		&& Values[1].IsValid() && Values[1]->TryGetNumber(OutSecond)
		&& Values[2].IsValid() && Values[2]->TryGetNumber(OutThird);
}

// Split a captured frame's name into its run prefix and check the frame index. A frame is
// <prefix>_frame_<four or more digits>.png, the prefix being <tag>_<run_timestamp> from manifest v5
// and mi_<tag>_<run_timestamp> before it. The marker is searched from the END, so a tag that itself
// contains "_frame_" still splits at the frame index. False for anything else.
static bool TrySplitCaptureFrameFilename(const FString& FrameFilename, FString& OutPrefix, int64& OutFrameIndex)
{
	const FString FrameMarker = TEXT("_frame_");
	const FString FrameExtension = TEXT(".png");
	const FString CleanFilename = FPaths::GetCleanFilename(FrameFilename);
	const int32 FrameMarkerIndex = CleanFilename.Find(FrameMarker, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	if (FrameMarkerIndex == INDEX_NONE || !CleanFilename.EndsWith(FrameExtension, ESearchCase::IgnoreCase))
	{
		return false;
	}
	const int32 FrameIndexStart = FrameMarkerIndex + FrameMarker.Len();
	const FString FrameIndexText = CleanFilename.Mid(FrameIndexStart, CleanFilename.Len() - FrameExtension.Len() - FrameIndexStart);
	if (FrameIndexText.Len() < 4)
	{
		return false;
	}
	for (const TCHAR FrameIndexCharacter : FrameIndexText)
	{
		if (!FChar::IsDigit(FrameIndexCharacter))
		{
			return false;
		}
	}
	OutPrefix = CleanFilename.Left(FrameMarkerIndex);
	OutFrameIndex = FCString::Atoi64(*FrameIndexText);
	return true;
}

// The frame index a captured frame's name carries, or -1 for a name that carries none.
static int64 ParseCaptureFrameIndex(const FString& FrameFilename)
{
	FString FramePrefix;
	int64 FrameIndex = -1;
	return TrySplitCaptureFrameFilename(FrameFilename, FramePrefix, FrameIndex) ? FrameIndex : -1;
}

// Capture order. The index is padded to four digits only, so past 9999 a lexical sort put frame_10000
// between frame_1000 and frame_1001 in the stamp pass, the sheets, the mp4 and frames[] alike.
static void SortCaptureFrameFilenames(TArray<FString>& FrameFilenames)
{
	FrameFilenames.Sort([](const FString& Left, const FString& Right)
	{
		const int64 LeftIndex = ParseCaptureFrameIndex(Left);
		const int64 RightIndex = ParseCaptureFrameIndex(Right);
		return LeftIndex != RightIndex ? LeftIndex < RightIndex : Left < Right;
	});
}

// A run filming several players keeps its frames in client_<N>/ folders, under a multi_client manifest that
// holds no frames of its own. True, with those folders by name, when Manifest is such a run's.
static bool FindPlayCheckClientFolders(const TSharedPtr<FJsonObject>& Manifest, TArray<FString>& OutClientFolders)
{
	OutClientFolders.Reset();
	FString ManifestKind;
	if (!Manifest.IsValid() || !Manifest->TryGetStringField(TEXT("manifest_kind"), ManifestKind) || ManifestKind != TEXT("multi_client"))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* ClientValues = nullptr;
	if (Manifest->TryGetArrayField(TEXT("clients"), ClientValues))
	{
		for (const TSharedPtr<FJsonValue>& ClientValue : *ClientValues)
		{
			const TSharedPtr<FJsonObject>* ClientObject = nullptr;
			FString Directory;
			if (ClientValue.IsValid() && ClientValue->TryGetObject(ClientObject) && (*ClientObject)->TryGetStringField(TEXT("directory"), Directory))
			{
				OutClientFolders.Add(Directory);
			}
		}
	}
	return true;
}

// True for the manifest of a run whose mp4 was encoded as its frames were drawn: frames[] lists the PNGs it kept, which
// need not be every frame the mp4 holds.
static bool IsPlayCheckRecorderManifest(const TSharedPtr<FJsonObject>& Manifest)
{
	bool bGpuRecorder = false;
	return Manifest.IsValid() && Manifest->TryGetBoolField(TEXT("gpu_recorder"), bGpuRecorder) && bGpuRecorder;
}

bool FPlayCheckBurstManager::ParseManifestForPostprocess(
	const FString& CaptureDir,
	FString& OutTag,
	FString& OutRunTimestamp,
	float& OutSlomoFactor,
	bool& OutFixedTimestep,
	FString& OutTimingModeName,
	int32& OutFixedFps,
	int32& OutDeliveredFrames,
	TArray<FString>& OutFrameFilenames,
	TMap<FString, TPair<double, int32>>& OutFrameTimings,
	TMap<FString, double>& OutFrameWallClocks,
	TMap<FString, FPlayCheckFrameCameraSample>& OutFrameCameraSamples,
	TMap<FString, FPlayCheckFrameEngineClock>& OutFrameEngineClocks,
	int32& OutManifestVersion,
	TSharedPtr<FJsonObject>& OutTimeDilationRecord,
	FFilmedMp4Record& OutFilmedMp4,
	TSharedPtr<FJsonObject>& OutRoot) const
{
	// Assigned before any early return, so a caller that ignores the bool never reads a stale
	// value. 1 is the pre-versioning floor: a manifest with no manifest_version field at all is a
	// v1, and reporting anything else would claim a guarantee it never made.
	OutManifestVersion = 1;
	// Same rule: this one becomes the composer's array bound, so it must never be left stale.
	OutDeliveredFrames = 0;

	const FString ManifestPath = CaptureDir / TEXT("manifest.json");
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *ManifestPath))
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: cannot read %ls", *ManifestPath);
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: malformed JSON in %ls", *ManifestPath);
		return false;
	}
	OutRoot = Root;

	if (!Root->TryGetStringField(TEXT("tag"), OutTag)
		|| !Root->TryGetStringField(TEXT("run_timestamp"), OutRunTimestamp))
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: missing tag/run_timestamp in %ls",
			*ManifestPath);
		return false;
	}
	// The tag names the mp4 a backfill writes, <run>/<tag>.mp4, so a hand-edited one like "../x" would
	// put it outside the run. Begin never writes such a tag.
	if (ContainsPlayCheckInvalidTagCharacter(OutTag) || OutTag.Replace(TEXT("."), TEXT("")).IsEmpty()
		|| FPaths::GetCleanFilename(OutTag) != OutTag)
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: tag '%ls' in %ls is not a single filename -- a capture never writes one like it",
			*OutTag, *ManifestPath);
		return false;
	}

	double SlomoDouble = 1.0;
	Root->TryGetNumberField(TEXT("slomo_factor"), SlomoDouble);
	OutSlomoFactor = static_cast<float>(SlomoDouble);

	// What the filmed run observed of its world's time dilation. A backfill films nothing, so it can
	// only republish the record; a manifest written before the record existed has none (null).
	const TSharedPtr<FJsonObject>* TimeDilationRecord = nullptr;
	OutTimeDilationRecord = Root->TryGetObjectField(TEXT("time_dilation"), TimeDilationRecord)
		? *TimeDilationRecord
		: TSharedPtr<FJsonObject>();

	// The filmed run's mp4 record. Every field is optional: an absent one reads empty or 0.
	OutFilmedMp4 = FFilmedMp4Record();
	Root->TryGetStringField(TEXT("mp4_status"), OutFilmedMp4.Mp4Status);
	Root->TryGetStringField(TEXT("mp4_codec_used"), OutFilmedMp4.Mp4CodecUsed);
	Root->TryGetStringField(TEXT("mp4_error"), OutFilmedMp4.Mp4Error);
	Root->TryGetStringField(TEXT("mp4_note"), OutFilmedMp4.Mp4Note);
	Root->TryGetNumberField(TEXT("playback_fps_used"), OutFilmedMp4.PlaybackFpsUsed);

	// Timing mode (manifest v2+). Absent in older manifests => dilation. fixed_fps governs the
	// playback cadence recomputation for fixed-timestep backfills. The raw string is handed back
	// as well as the fixed-timestep verdict, because a backfill rewrites this manifest and must
	// re-record the path that originally ran rather than relabel it from its own options -- an
	// older manifest whose realtime run was mislabelled "dilation" therefore keeps saying so,
	// which is correct: an existing artifact is a historical record and is never migrated.
	FString TimingModeField;
	OutTimingModeName = Root->TryGetStringField(TEXT("timing_mode"), TimingModeField)
		? TimingModeField : FString();
	OutFixedTimestep = OutTimingModeName == TEXT("fixed");
	OutFixedFps = 30;
	int32 FixedFpsField = 0;
	if (Root->TryGetNumberField(TEXT("fixed_fps"), FixedFpsField) && FixedFpsField > 0)
	{
		OutFixedFps = FixedFpsField;
	}

	int32 DeliveredFramesField = 0;
	if (Root->TryGetNumberField(TEXT("delivered_frames"), DeliveredFramesField))
	{
		OutDeliveredFrames = DeliveredFramesField;
	}

	OutFrameFilenames.Reset();
	const TArray<TSharedPtr<FJsonValue>>* FramesArrayPtr = nullptr;
	if (Root->TryGetArrayField(TEXT("frames"), FramesArrayPtr))
	{
		for (const TSharedPtr<FJsonValue>& FrameValue : *FramesArrayPtr)
		{
			FString FrameStr;
			if (FrameValue.IsValid() && FrameValue->TryGetString(FrameStr))
			{
				OutFrameFilenames.Add(FrameStr);
			}
		}
	}

	// A run filmed with stills sheets or none lists no frame PNG, and a recorder run only the stills it kept; the rows name
	// the frames the mp4 holds.
	const TArray<TSharedPtr<FJsonValue>>* RowsOfDroppedFrames = nullptr;
	if ((OutFrameFilenames.IsEmpty() || IsPlayCheckRecorderManifest(Root)) && Root->TryGetArrayField(TEXT("frame_timings"), RowsOfDroppedFrames))
	{
		OutFrameFilenames.Reset();
		for (const TSharedPtr<FJsonValue>& RowValue : *RowsOfDroppedFrames)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString RowFilename;
			int32 RowMp4Frame = INDEX_NONE;
			if (RowValue.IsValid() && RowValue->TryGetObject(Row) && (*Row)->TryGetStringField(TEXT("file"), RowFilename)
				&& (*Row)->TryGetNumberField(TEXT("mp4_frame"), RowMp4Frame) && RowMp4Frame >= 0)
			{
				OutFrameFilenames.Add(RowFilename);
			}
		}
	}

	if (OutDeliveredFrames < 0)
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: %ls claims delivered_frames=%d, which is negative",
			*ManifestPath, OutDeliveredFrames);
		OutDeliveredFrames = 0;
		return false;
	}
	// The same bound the capture options hold a run to; a manifest is read back, not validated, so an
	// older or edited one could otherwise hand the encoder a rate no capture can film.
	if (OutFixedFps > FPlayCheckBurstOptions::MaxFps)
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: %ls claims fixed_fps=%d, more than the %d a capture allows",
			*ManifestPath, OutFixedFps, FPlayCheckBurstOptions::MaxFps);
		return false;
	}
	if (OutDeliveredFrames == 0)
	{
		OutDeliveredFrames = OutFrameFilenames.Num();
	}
	// delivered_frames comes off disk and is the ONLY bound the composer's two loops index
	// CapturedFrameFilenames by. A manifest that claims more frames than it lists -- hand-edited,
	// copied between runs, written by another tool -- is rejected here beside the other parse
	// errors rather than read out of bounds later.
	if (OutDeliveredFrames > OutFrameFilenames.Num())
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ParseManifestForPostprocess: %ls claims delivered_frames=%d but its frames[] lists only %d",
			*ManifestPath, OutDeliveredFrames, OutFrameFilenames.Num());
		return false;
	}

	// frames[] also names the mp4's input: the encode reads exactly these files, in sorted order. An
	// entry that is not a frame name, or one with another prefix -- a partly renamed directory, frames
	// copied in from a different run -- would be silently spliced into the mp4, so both are refused here.
	FString FirstFramePrefix;
	for (int32 FrameIndex = 0; FrameIndex < OutFrameFilenames.Num(); ++FrameIndex)
	{
		const FString& FrameFilename = OutFrameFilenames[FrameIndex];
		// The split below checks only the clean name, and the backfill reads the entry as given, so a
		// directory part would reach outside the run directory; refused as the compose reader refuses it.
		if (FPaths::GetCleanFilename(FrameFilename) != FrameFilename)
		{
			UE_LOGF(LogPlayCheck, Error,
				"FPlayCheckBurstManager::ParseManifestForPostprocess: %ls lists frame '%ls', which is not a filename inside the run directory",
				*ManifestPath, *FrameFilename);
			return false;
		}
		FString FramePrefix;
		int64 CapturedFrameIndex = -1;
		if (!TrySplitCaptureFrameFilename(FrameFilename, FramePrefix, CapturedFrameIndex))
		{
			UE_LOGF(LogPlayCheck, Error,
				"FPlayCheckBurstManager::ParseManifestForPostprocess: %ls lists frame '%ls', which is not <prefix>_frame_NNNN.png",
				*ManifestPath, *FrameFilename);
			return false;
		}
		if (FrameIndex == 0)
		{
			FirstFramePrefix = FramePrefix;
		}
		else if (!FramePrefix.Equals(FirstFramePrefix, ESearchCase::CaseSensitive))
		{
			UE_LOGF(LogPlayCheck, Error,
				"FPlayCheckBurstManager::ParseManifestForPostprocess: %ls lists frame '%ls' with prefix '%ls', but frames[0] '%ls' has prefix '%ls'",
				*ManifestPath, *FrameFilename, *FramePrefix, *OutFrameFilenames[0], *FirstFramePrefix);
			return false;
		}
	}

	// frame_timings[] (manifest v3) back into the three per-frame maps. Without this a backfill ran
	// with all three empty and then REWROTE this array from them, replacing every real world clock,
	// wall clock, lens pose and subject reading with the sentinel form -- unrecoverable loss of the
	// record on an artifact that already held it. Keys are read exactly as WriteManifestV2 writes
	// them; nothing is renamed and no field is derived here (camera_step_* is recomputed by the
	// writer's sorted loop from these absolute values).
	OutFrameTimings.Reset();
	OutFrameWallClocks.Reset();
	OutFrameCameraSamples.Reset();
	OutFrameEngineClocks.Reset();
	const TArray<TSharedPtr<FJsonValue>>* TimingsArrayPtr = nullptr;
	if (Root->TryGetArrayField(TEXT("frame_timings"), TimingsArrayPtr))
	{
		for (const TSharedPtr<FJsonValue>& TimingValue : *TimingsArrayPtr)
		{
			const TSharedPtr<FJsonObject>* TimingObjectPtr = nullptr;
			if (!TimingValue.IsValid() || !TimingValue->TryGetObject(TimingObjectPtr))
			{
				continue;
			}
			const TSharedPtr<FJsonObject>& TimingObject = *TimingObjectPtr;

			FString EntryFilename;
			if (!TimingObject->TryGetStringField(TEXT("file"), EntryFilename) || EntryFilename.IsEmpty())
			{
				continue;
			}

			// A negative world clock is the written "no clock available" sentinel, so it is left
			// absent rather than reloaded as a reading: a frame that had no timing must still have
			// none after the round trip.
			double WorldElapsedTime = -1.0;
			int32 WorldTickCounter = -1;
			TimingObject->TryGetNumberField(TEXT("world_elapsed_time"), WorldElapsedTime);
			TimingObject->TryGetNumberField(TEXT("world_tick_counter"), WorldTickCounter);
			if (WorldElapsedTime >= 0.0)
			{
				OutFrameTimings.Add(EntryFilename, TPair<double, int32>(WorldElapsedTime, WorldTickCounter));
			}

			double WallClockTime = -1.0;
			if (TimingObject->TryGetNumberField(TEXT("wall_clock_time"), WallClockTime)
				&& WallClockTime >= 0.0)
			{
				OutFrameWallClocks.Add(EntryFilename, WallClockTime);
			}

			// manifest v6. Absent from older rows, and -1 is the written sentinel, so either way the
			// frame round-trips with no reading rather than a made-up one.
			FPlayCheckFrameEngineClock EngineClock;
			TimingObject->TryGetNumberField(TEXT("engine_frame"), EngineClock.EngineFrame);
			TimingObject->TryGetNumberField(TEXT("world_time_seconds"), EngineClock.WorldTimeSeconds);
			if (EngineClock.EngineFrame >= 0 || EngineClock.WorldTimeSeconds >= 0.0)
			{
				OutFrameEngineClocks.Add(EntryFilename, EngineClock);
			}

			// The field of view is the presence test for the camera half: its domain excludes
			// negatives, so -1.0 is unambiguously the sentinel, while a location or a rotation of
			// -1,-1,-1 is a legal reading. A null triplet (the current absence form) fails the
			// triplet read and lands here as absent too.
			double CameraFieldOfViewDegrees = -1.0;
			double LocationX = 0.0;
			double LocationY = 0.0;
			double LocationZ = 0.0;
			double RotationPitch = 0.0;
			double RotationYaw = 0.0;
			double RotationRoll = 0.0;
			const bool bCameraSamplePresent =
				TimingObject->TryGetNumberField(TEXT("camera_fov_deg"), CameraFieldOfViewDegrees)
				&& CameraFieldOfViewDegrees >= 0.0
				&& TryReadManifestNumberTriplet(TimingObject, TEXT("camera_location_uu"),
					LocationX, LocationY, LocationZ)
				&& TryReadManifestNumberTriplet(TimingObject, TEXT("camera_rotation_deg"),
					RotationPitch, RotationYaw, RotationRoll);
			if (bCameraSamplePresent)
			{
				FPlayCheckFrameCameraSample CameraSample;
				CameraSample.Location = FVector(LocationX, LocationY, LocationZ);
				CameraSample.Rotation = FRotator(RotationPitch, RotationYaw, RotationRoll);
				CameraSample.FieldOfViewDegrees = static_cast<float>(CameraFieldOfViewDegrees);
				// subject_id is the authoritative absence test for the subject half -- the numbers
				// beside it share their sentinel with legal values -- so the distance and the
				// bearing are only taken when a subject was actually named.
				TimingObject->TryGetStringField(TEXT("subject_id"), CameraSample.SubjectId);
				if (!CameraSample.SubjectId.IsEmpty())
				{
					TimingObject->TryGetNumberField(TEXT("subject_distance_uu"),
						CameraSample.SubjectDistanceUu);
					TimingObject->TryGetNumberField(TEXT("subject_bearing_deg"),
						CameraSample.SubjectBearingDegrees);
				}
				OutFrameCameraSamples.Add(EntryFilename, CameraSample);
			}
		}
	}

	Root->TryGetNumberField(TEXT("manifest_version"), OutManifestVersion);
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::ParseManifestForPostprocess: parsed %ls (manifest_version=%d, tag=%ls, frames=%d, reloaded world_clocks=%d wall_clocks=%d camera_samples=%d engine_clocks=%d)",
		*ManifestPath, OutManifestVersion, *OutTag, OutFrameFilenames.Num(),
		OutFrameTimings.Num(), OutFrameWallClocks.Num(), OutFrameCameraSamples.Num(),
		OutFrameEngineClocks.Num());
	return OutFrameFilenames.Num() > 0;
}

uint64 FPlayCheckBurstManager::Postprocess(const FString& CaptureDir, const FPlayCheckBurstOptions& Options,
	FString& OutError)
{
	// The same gate as Begin(). A 0 token with a reason rather than an exception, because an
	// exception crossing a script binding boundary tends to arrive as an opaque "C++ exception"
	// string with the diagnostic lost.
	OutError.Reset();
	if (!PrepareForNewRun(OutError))
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Postprocess: dir=%ls refused -- %ls", *CaptureDir, *OutError);
		return 0;
	}

	FString ParsedTag;
	FString ParsedRunTimestamp;
	float ParsedSlomoFactor = 1.0f;
	bool ParsedFixedTimestep = false;
	FString ParsedTimingModeName;
	int32 ParsedFixedFps = 30;
	int32 ParsedDeliveredFrames = 0;
	TArray<FString> ParsedFrameFilenames;
	TMap<FString, TPair<double, int32>> ParsedFrameTimings;
	TMap<FString, double> ParsedFrameWallClocks;
	TMap<FString, FPlayCheckFrameCameraSample> ParsedFrameCameraSamples;
	TMap<FString, FPlayCheckFrameEngineClock> ParsedFrameEngineClocks;
	int32 ParsedManifestVersion = 1;
	TSharedPtr<FJsonObject> ParsedTimeDilationRecord;
	FFilmedMp4Record ParsedFilmedMp4;
	TSharedPtr<FJsonObject> ParsedManifestRoot;
	const bool bParsed = ParseManifestForPostprocess(
		CaptureDir, ParsedTag, ParsedRunTimestamp,
		ParsedSlomoFactor, ParsedFixedTimestep, ParsedTimingModeName, ParsedFixedFps,
		ParsedDeliveredFrames, ParsedFrameFilenames,
		ParsedFrameTimings, ParsedFrameWallClocks, ParsedFrameCameraSamples, ParsedFrameEngineClocks,
		ParsedManifestVersion, ParsedTimeDilationRecord, ParsedFilmedMp4, ParsedManifestRoot);
	if (!bParsed)
	{
		// A run that filmed several players is a folder of runs: each client_<N>/ is a complete run that
		// backfills on its own, and the folder above them has no frames to compose.
		TArray<FString> ClientFolders;
		if (FindPlayCheckClientFolders(ParsedManifestRoot, ClientFolders))
		{
			OutError = FString::Printf(
				TEXT("%s is a run that filmed several players, whose frames are in its client folders -- postprocess one of those instead: %s"),
				*CaptureDir, *FString::Join(ClientFolders, TEXT(", ")));
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Postprocess: refused -- %ls", *OutError);
			return 0;
		}
		FString FilmedStills;
		if (ParsedManifestRoot.IsValid() && ParsedManifestRoot->TryGetStringField(TEXT("stills"), FilmedStills) && FilmedStills == TEXT("none")
			&& ParsedFrameFilenames.IsEmpty())
		{
			OutError = FString::Printf(
				TEXT("%s was filmed with stills=none and its manifest lists no frame to compose sheets from; MakeContactSheet and ExtractStills read its mp4 directly"),
				*CaptureDir);
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Postprocess: refused -- %ls", *OutError);
			return 0;
		}
		// Return 0 rather than throw, for the same reason as the gate above: callers treat a 0 token
		// as a failure and report OutError.
		OutError = TEXT("its manifest.json is missing or malformed (see LogPlayCheck above)");
		// A run killed mid-capture has no manifest, but its fragmented partial mp4s may still play: name them.
		// Without a manifest the tag comes from the layout, <tag>/<run>[/client_<N>], since a tag may itself hold ".partial.".
		FString RunDir = FPaths::ConvertRelativePathToFull(CaptureDir);
		FPaths::NormalizeDirectoryName(RunDir);
		if (FPaths::GetCleanFilename(RunDir).StartsWith(TEXT("client_")))
		{
			RunDir = FPaths::GetPath(RunDir);
		}
		const FString RunTag = ParsedTag.IsEmpty() ? FPaths::GetCleanFilename(FPaths::GetPath(RunDir)) : ParsedTag;
		const FString CombinedTag = FPaths::GetBaseFilename(PlayCheckCombinedMp4Filename);
		// Only the run folder and its client folders: a tag folder of many runs must not be walked here.
		TArray<FString> ClientDirNames;
		IFileManager::Get().FindFiles(ClientDirNames, *(CaptureDir / TEXT("client_*")), false, true);
		TArray<FString> PartialMp4Paths;
		auto AddPartials = [&PartialMp4Paths, &RunTag, &CombinedTag](const FString& Dir, const bool bAcceptCombined)
		{
			TArray<FString> Filenames;
			IFileManager::Get().FindFiles(Filenames, *(Dir / TEXT("*.mp4")), true, false);
			for (const FString& Filename : Filenames)
			{
				if (IsPlayCheckPartialMp4Filename(Filename, RunTag) || (bAcceptCombined && IsPlayCheckPartialMp4Filename(Filename, CombinedTag)))
				{
					PartialMp4Paths.Add(Dir / Filename);
				}
			}
		};
		// combined.mp4 exists only at the root of a run that filmed several players.
		AddPartials(CaptureDir, !ClientDirNames.IsEmpty());
		for (const FString& ClientDirName : ClientDirNames)
		{
			AddPartials(CaptureDir / ClientDirName, false);
		}
		if (!PartialMp4Paths.IsEmpty())
		{
			PartialMp4Paths.Sort();
			TArray<FString> DescribedPaths;
			for (const FString& PartialMp4Path : PartialMp4Paths)
			{
				DescribedPaths.Add(FString::Printf(TEXT("%s (%s)"), *PartialMp4Path, DescribePlayCheckMp4Contents(ReadPlayCheckMp4Contents(PartialMp4Path))));
			}
			OutError += FString::Printf(
				TEXT("; it holds the mp4 of a recording or encode that was never published, e.g. one a crash cut short: %s"),
				*FString::Join(DescribedPaths, TEXT(", ")));
		}
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::Postprocess: manifest.json missing or malformed in %ls",
			*CaptureDir);
		return 0;
	}

	// Rows whose PNG is not on disk and whose mp4 frame the manifest names: every row of a run filmed with stills sheets
	// or none, and a frame PNG gone missing from any other. The compose writes them back from the mp4 first, so the mp4
	// must be there.
	TArray<FPlayCheckMp4Still> ParsedMp4Stills;
	const TArray<TSharedPtr<FJsonValue>>* ParsedRows = nullptr;
	if (ParsedManifestRoot->TryGetArrayField(TEXT("frame_timings"), ParsedRows))
	{
		const TSet<FString> ParsedFrameFilenameSet(ParsedFrameFilenames);
		for (const TSharedPtr<FJsonValue>& RowValue : *ParsedRows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FPlayCheckMp4Still Still;
			if (RowValue.IsValid() && RowValue->TryGetObject(Row) && (*Row)->TryGetStringField(TEXT("file"), Still.Filename)
				&& (*Row)->TryGetNumberField(TEXT("mp4_frame"), Still.Mp4Frame) && Still.Mp4Frame >= 0
				&& ParsedFrameFilenameSet.Contains(Still.Filename) && !IFileManager::Get().FileExists(*(CaptureDir / Still.Filename)))
			{
				ParsedMp4Stills.Add(MoveTemp(Still));
			}
		}
		ParsedMp4Stills.Sort([](const FPlayCheckMp4Still& Left, const FPlayCheckMp4Still& Right) { return Left.Mp4Frame < Right.Mp4Frame; });
	}
	const FString ParsedMp4Path = CaptureDir / FString::Printf(TEXT("%s.mp4"), *ParsedTag);
	if (!ParsedMp4Stills.IsEmpty() && !IFileManager::Get().FileExists(*ParsedMp4Path))
	{
		OutError = FString::Printf(
			TEXT("%s keeps no PNG of %d of its %d frames, and the mp4 that holds them, %s, is missing, so there is nothing to compose them from"),
			*CaptureDir, ParsedMp4Stills.Num(), ParsedFrameFilenames.Num(), *ParsedMp4Path);
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager::Postprocess: refused -- %ls", *OutError);
		return 0;
	}

	// Seed active-run state — same fields Begin() sets up.
	ActiveTag = ParsedTag;
	ActiveRunTimestamp = ParsedRunTimestamp;
	ActiveOutputDirectory = FPaths::ConvertRelativePathToFull(CaptureDir);
	// A backfill films nothing: its one record has no player and no viewport, only the run's files.
	FilmedClients.Reset();
	PipelineClientIndex = 0;
	CompletedClientResults.Reset();
	MultiClientFailureReason.Reset();
	CrossClientGridAlignment.Reset();
	CrossClientGridEngineFrames.Reset();
	CrossClientGridMomentsWallClock.Reset();
	CrossClientGridSkipReason.Reset();
	RealtimeEncoderFailedPlayers.Reset();
	CrossClientRecord = FPlayCheckCrossClientRecord();
	bCrossClientStageRan = false;
	PlayersAtBegin.Reset();
	FPlayCheckFilmedClient& BackfillClient = FilmedClients.AddDefaulted_GetRef();
	BackfillClient.OutputDirectory = ActiveOutputDirectory;
	BackfillClient.CapturedFrameFilenames = ParsedFrameFilenames;
	FString ParsedStillsPixels;
	ParsedManifestRoot->TryGetStringField(TEXT("stills_pixels"), ParsedStillsPixels);
	// Also a run an earlier backfill wrote back from its mp4: while that mp4 stands it is the footage, not its frames.
	BackfillClient.bStillsFromMp4 = !ParsedMp4Stills.IsEmpty()
		|| (ParsedStillsPixels == TEXT("mp4") && IFileManager::Get().FileExists(*ParsedMp4Path));
	BackfillClient.Mp4Stills = MoveTemp(ParsedMp4Stills);
	// The run's own per-frame record, carried forward rather than started empty. The manifest write
	// at the end of this backfill rebuilds frame_timings[] from exactly these maps, so an empty seed
	// here was itself the data loss.
	BackfillClient.CapturedFrameTimingsByFilename = ParsedFrameTimings;
	BackfillClient.CapturedFrameWallClockByFilename = ParsedFrameWallClocks;
	BackfillClient.CapturedFrameCameraByFilename = ParsedFrameCameraSamples;
	BackfillClient.CapturedFrameEngineClockByFilename = ParsedFrameEngineClocks;
	// Republish the version the rows were SAMPLED under, never this build's. A backfill rewrites
	// manifest.json from maps it just reloaded; stamping CurrentManifestVersion onto v3 rows would
	// promote a one-tick-early record to "corrected" without touching a single reading, and there
	// would then be no way left to tell the two apart.
	//
	// Only from 3 upwards, because only from 3 are there rows to carry an attribution. A v1 or v2
	// manifest has no frame_timings[] at all, so the backfill reloads nothing and the file it
	// writes is a current-shape body of pure sentinels; republishing "1" over that would label a
	// current-shape file with a version whose readers do not expect the array to be there. It is
	// published as 4 and not as the current version because version 5 also means the frames on disk
	// carry no "mi_" prefix, and a v1/v2 run's frames all do; with every row a sentinel, 4 misstates
	// no attribution either.
	ActiveManifestVersion = (ParsedManifestVersion >= 3) ? ParsedManifestVersion : LastPrefixedFrameManifestVersion;
	BackfillClient.DeliveredFrameCount = ParsedDeliveredFrames;
	RequestedFrameCount = ParsedDeliveredFrames;
	ActiveOptions = Options;
	// A backfill never runs the realtime recorder; a Realtime run's backfill is recognised by its
	// reloaded timing_mode instead. Left set, the option sent every backfill down the live realtime
	// branch, which encodes nothing.
	ActiveOptions.bRealtime = false;
	ReloadedTimeDilationRecord = ParsedTimeDilationRecord;
	ReloadedFilmedMp4 = ParsedFilmedMp4;
	ReloadedManifestRoot = ParsedManifestRoot;
	// The run's log_summary, so the backfill's result reports the errors its manifest keeps verbatim. A manifest
	// written before log_summary existed has none, and the result says zero.
	const TSharedPtr<FJsonObject>* ReloadedLogSummary = nullptr;
	if (ParsedManifestRoot->TryGetObjectField(TEXT("log_summary"), ReloadedLogSummary))
	{
		(*ReloadedLogSummary)->TryGetNumberField(TEXT("error_count"), RunLogErrorCount);
		(*ReloadedLogSummary)->TryGetNumberField(TEXT("warning_count"), RunLogWarningCount);
		(*ReloadedLogSummary)->TryGetNumberField(TEXT("script_error_count"), RunLogScriptErrorCount);
		const TArray<TSharedPtr<FJsonValue>>* ReloadedTopMessages = nullptr;
		if ((*ReloadedLogSummary)->TryGetArrayField(TEXT("top_messages"), ReloadedTopMessages))
		{
			for (const TSharedPtr<FJsonValue>& ReloadedTopMessage : *ReloadedTopMessages)
			{
				const TSharedPtr<FJsonObject>* TopMessageObject = nullptr;
				if (!ReloadedTopMessage->TryGetObject(TopMessageObject))
				{
					continue;
				}
				UE::PlayCheckScene::FLogMessageCount& TopMessage = RunLogTopMessages.AddDefaulted_GetRef();
				(*TopMessageObject)->TryGetStringField(TEXT("category"), TopMessage.Category);
				(*TopMessageObject)->TryGetStringField(TEXT("verbosity"), TopMessage.Verbosity);
				(*TopMessageObject)->TryGetStringField(TEXT("message"), TopMessage.Message);
				(*TopMessageObject)->TryGetStringField(TEXT("call_stack"), TopMessage.CallStack);
				(*TopMessageObject)->TryGetNumberField(TEXT("count"), TopMessage.Count);
			}
		}
	}
	// The run's lost frames, so the backfill's result counts them as its manifest lists them.
	const TArray<TSharedPtr<FJsonValue>>* ReloadedMissingFrames = nullptr;
	if (ParsedManifestRoot->TryGetArrayField(TEXT("missing_frames"), ReloadedMissingFrames))
	{
		for (const TSharedPtr<FJsonValue>& MissingFrame : *ReloadedMissingFrames)
		{
			BackfillClient.MissingFrameFilenames.Add(MissingFrame->AsString());
		}
	}
	// And why each was lost, absent before the reasons were recorded.
	const TSharedPtr<FJsonObject>* ReloadedMissingReasons = nullptr;
	if (ParsedManifestRoot->TryGetObjectField(TEXT("missing_frame_reasons"), ReloadedMissingReasons))
	{
		for (const auto& Reason : (*ReloadedMissingReasons)->Values)
		{
			int32 Count = 0;
			if (Reason.Value.IsValid() && Reason.Value->TryGetNumber(Count))
			{
				BackfillClient.LostFrameReasons.Add(FString(Reason.Key), Count);
			}
		}
	}
	// Likewise the recipe's state as the run was filmed, so the result agrees with the manifest rewritten below.
	bLightingRecipeSuppressedAtEnd = false;
	ParsedManifestRoot->TryGetBoolField(TEXT("lighting_recipe_suppressed"), bLightingRecipeSuppressedAtEnd);
	ParsedManifestRoot->TryGetNumberField(TEXT("frames_not_drawn"), BackfillClient.FramesNotDrawn);
	// The frames on disk are the filmed run's, so their size and source are republished; absent before they were recorded.
	// A Fixed or Dilation backfill re-encodes its mp4, whose size then replaces mp4_size; a Realtime one keeps its mp4 and
	// the size it was filmed at.
	BackfillClient.FrameSize = ReadSizeJson(*ParsedManifestRoot, TEXT("frame_size")).Get(FIntPoint::ZeroValue);
	// A manifest older than capture_frame_size lists frames as they were captured.
	BackfillClient.CaptureFrameSize = ParsedManifestRoot->HasField(TEXT("capture_frame_size"))
		? ReadSizeJson(*ParsedManifestRoot, TEXT("capture_frame_size")).Get(FIntPoint::ZeroValue) : BackfillClient.FrameSize;
	BackfillClient.Resolution = ReadSizeJson(*ParsedManifestRoot, TEXT("resolution"));
	BackfillClient.Mp4Size = ReadSizeJson(*ParsedManifestRoot, TEXT("mp4_size")).Get(FIntPoint::ZeroValue);
	ParsedManifestRoot->TryGetStringField(TEXT("frame_source"), BackfillClient.FrameSource);
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: backfill of %ls reloaded frame_size=%dx%d frame_source=%ls resolution=%ls mp4_size=%dx%d",
		*ActiveOutputDirectory, BackfillClient.FrameSize.X, BackfillClient.FrameSize.Y,
		BackfillClient.FrameSource.IsEmpty() ? TEXT("null") : *BackfillClient.FrameSource,
		BackfillClient.Resolution.IsSet() ? *FString::Printf(TEXT("%dx%d"), BackfillClient.Resolution->X, BackfillClient.Resolution->Y) : TEXT("null"),
		BackfillClient.Mp4Size.X, BackfillClient.Mp4Size.Y);
	// The Realtime run's per-frame mp4 index as its manifest names it (null on the screenshot paths, absent before it
	// existed), so the backfill's result names the sidecar it leaves untouched beside the shot ends' first mp4 frames, on
	// the paths that write no manifest as well.
	FString ReloadedMp4FramesFilename;
	if (ParsedManifestRoot->TryGetStringField(TEXT("mp4_frames_path"), ReloadedMp4FramesFilename))
	{
		// The result joins the name to the run directory, so only the name PlayCheck writes is taken: anything else, a
		// directory part or "..", could point outside it.
		if (ReloadedMp4FramesFilename == PlayCheckMp4FramesFilename)
		{
			BackfillClient.Mp4FramesFilename = ReloadedMp4FramesFilename;
		}
		else
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager::Postprocess: %ls names mp4_frames_path '%ls', not the %ls PlayCheck writes beside the mp4, so the backfill publishes no index and no first_mp4_frame_after",
				*CaptureDir, *ReloadedMp4FramesFilename, PlayCheckMp4FramesFilename);
		}
	}
	// The staged shots that ended while the run filmed, first frames included, so the backfill's result names them as its
	// manifest lists them.
	const TArray<TSharedPtr<FJsonValue>>* ReloadedShotsEnded = nullptr;
	if (ParsedManifestRoot->TryGetArrayField(TEXT("shots_ended"), ReloadedShotsEnded))
	{
		for (const TSharedPtr<FJsonValue>& ReloadedShotEnd : *ReloadedShotsEnded)
		{
			const TSharedPtr<FJsonObject>* ShotEndObject = nullptr;
			if (!ReloadedShotEnd->TryGetObject(ShotEndObject))
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager::Postprocess: a shots_ended entry in %ls is not an object, so the backfill's result leaves it out",
					*CaptureDir);
				continue;
			}
			FPlayCheckBurstShotEnd& ShotEnd = BackfillClient.ShotsEnded.AddDefaulted_GetRef();
			(*ShotEndObject)->TryGetStringField(TEXT("reason"), ShotEnd.End.Reason);
			(*ShotEndObject)->TryGetStringField(TEXT("subject_id"), ShotEnd.End.Progress.SubjectId);
			(*ShotEndObject)->TryGetNumberField(TEXT("shot_frames"), ShotEnd.End.Progress.FramesElapsed);
			(*ShotEndObject)->TryGetNumberField(TEXT("shot_world_seconds"), ShotEnd.End.Progress.ElapsedWorldSeconds);
			(*ShotEndObject)->TryGetNumberField(TEXT("budget_frames"), ShotEnd.End.Progress.BudgetFrames);
			(*ShotEndObject)->TryGetNumberField(TEXT("budget_world_seconds"), ShotEnd.End.Progress.BudgetSeconds);
			(*ShotEndObject)->TryGetNumberField(TEXT("engine_frame"), ShotEnd.End.EngineFrame);
			(*ShotEndObject)->TryGetNumberField(TEXT("world_time_seconds"), ShotEnd.End.WorldTimeSeconds);
			(*ShotEndObject)->TryGetNumberField(TEXT("wall_clock_time"), ShotEnd.End.WallClockSeconds);
			(*ShotEndObject)->TryGetBoolField(TEXT("ended_before_camera_update"), ShotEnd.End.bEndedBeforeCameraUpdate);
			(*ShotEndObject)->TryGetBoolField(TEXT("camera_held_by_pause"), ShotEnd.End.bCameraHeldByPause);
			(*ShotEndObject)->TryGetStringField(TEXT("first_frame_after"), ShotEnd.FirstFrameAfter);
			// Null on the screenshot paths and absent from a manifest that predates it; either leaves INDEX_NONE. It names a
			// line of the index, so without one published it is nulled in the shots_ended the backfill republishes as well.
			if (BackfillClient.Mp4FramesFilename.IsEmpty())
			{
				if ((*ShotEndObject)->HasField(TEXT("first_mp4_frame_after")))
				{
					(*ShotEndObject)->SetField(TEXT("first_mp4_frame_after"), MakeShared<FJsonValueNull>());
				}
			}
			else
			{
				(*ShotEndObject)->TryGetNumberField(TEXT("first_mp4_frame_after"), ShotEnd.FirstMp4FrameAfter);
			}
		}
	}
	// The lighting settle windows the filmed run recorded, republished as they were (a backfill settles nothing).
	LightingSettleWindows.Reset();
	const TArray<TSharedPtr<FJsonValue>>* SettleEventsPtr = nullptr;
	if (ParsedManifestRoot->TryGetArrayField(TEXT("lighting_settle"), SettleEventsPtr))
	{
		for (const TSharedPtr<FJsonValue>& EventValue : *SettleEventsPtr)
		{
			const TSharedPtr<FJsonObject>* EventObjectPtr = nullptr;
			double FirstFrame = 0.0;
			double EndFrame = 0.0;
			FLightingSettleWindow Window;
			if (EventValue.IsValid() && EventValue->TryGetObject(EventObjectPtr)
				&& (*EventObjectPtr)->TryGetNumberField(TEXT("first_engine_frame"), FirstFrame)
				&& (*EventObjectPtr)->TryGetStringField(TEXT("reason"), Window.Reason))
			{
				Window.FirstEngineFrame = static_cast<int64>(FirstFrame);
				// A null end is an open-ended window: the run ended while that settle still ran.
				Window.EndEngineFrame = (*EventObjectPtr)->TryGetNumberField(TEXT("end_engine_frame"), EndFrame)
					? static_cast<int64>(EndFrame) : MAX_int64;
				LightingSettleWindows.Add(MoveTemp(Window));
			}
		}
	}
	// Marks every downstream stage as operating on frames that are already on disk and already
	// stamped, which is what keeps the stamp pass off them.
	bBackfillRun = true;
	// Recompute playback_fps default from manifest's slomo UNLESS opts overrides.
	ActiveOptions.SlomoFactor = ParsedSlomoFactor;
	// Recover the original timing mode so ComputePlaybackFps/manifest reflect how the frames were
	// actually spaced (fixed-timestep => FixedFps cadence), not a defaulted dilation assumption.
	ActiveOptions.bFixedTimestep = ParsedFixedTimestep;
	ActiveOptions.FixedFps = ParsedFixedFps;
	// The stride the frames were filmed at sets their real-time playback rate as the cadence does; the
	// backfill's own Every says nothing about frames already on disk.
	int32 ParsedIntervalRenderFrames = 1;
	ParsedManifestRoot->TryGetNumberField(TEXT("interval_render_frames"), ParsedIntervalRenderFrames);
	ActiveOptions.IntervalRenderFrames = FMath::Max(1, ParsedIntervalRenderFrames);
	// Carry the ORIGINAL run's timing_mode through the rewrite. A backfill's own options describe
	// how the sheets and the mp4 are to be rebuilt, not how the frames on disk were filmed, so
	// re-deriving the field here would relabel a realtime run as "dilation" a second time.
	//
	// Two narrowings, both of which are the same rule as the writer's: the value is only carried
	// when it is one this system publishes, and the pre-v2 fallback derives ONLY from the recovered
	// fixed-timestep cadence. ResolveTimingModeName is deliberately not used here -- it would
	// return "realtime" for a backfill handed bRealtime, and a backfill replays frames already on
	// disk, so it can never have run the present hook that name refers to.
	const bool bParsedTimingModeIsPublished =
		ParsedTimingModeName == TEXT("realtime")
		|| ParsedTimingModeName == TEXT("fixed")
		|| ParsedTimingModeName == TEXT("dilation");
	if (!ParsedTimingModeName.IsEmpty() && !bParsedTimingModeIsPublished)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager::Postprocess: manifest timing_mode='%ls' is not one of realtime|fixed|dilation -- deriving from the recovered cadence instead of republishing it",
			*ParsedTimingModeName);
	}
	ActiveTimingModeName = bParsedTimingModeIsPublished
		? ParsedTimingModeName
		: (ActiveOptions.bFixedTimestep ? TEXT("fixed") : TEXT("dilation"));

	// Wipe prior mp4/sheet state so the manifest write doesn't carry stale fields.
	ResetComposedSheets();
	Mp4StatusDuringRun.Reset();
	bMp4EncodeAttempted = false;
	Mp4ErrorDuringRun.Reset();
	Mp4NoteDuringRun.Reset();
	ResolvedPlaybackFpsRequested = 0;
	ResolvedPlaybackFpsUsed = 0;
	bStampPassDone = false;
	StampedCount = 0;
	StampWaitTickCount = 0;
	bSheetsComposed = false;
	FramesUntilNextRequest = 0;
	bEndRequested = false;

	ActiveRunToken = NextRunToken++;
	State = EPlayCheckBurstState::ComposingSheets;  // Tick() picks it up next frame.

	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::Postprocess: seeded for backfill — dir=%ls tag=%ls frames=%d slomo=%.3f token=%llu republishing manifest_version=%d reloaded world_clocks=%d wall_clocks=%d camera_samples=%d",
		*ActiveOutputDirectory, *ActiveTag, BackfillClient.DeliveredFrameCount, ActiveOptions.SlomoFactor, ActiveRunToken,
		ActiveManifestVersion,
		BackfillClient.CapturedFrameTimingsByFilename.Num(), BackfillClient.CapturedFrameWallClockByFilename.Num(),
		BackfillClient.CapturedFrameCameraByFilename.Num());
	return ActiveRunToken;
}

FPlayCheckLiveInputDisplayDemand FPlayCheckBurstManager::GetLiveInputDisplayDemand() const
{
	FPlayCheckLiveInputDisplayDemand Demand;
	Demand.SampleEveryEncodedFrames = FMath::Max(1, ActiveOptions.SampleEveryEncodedFrames);
	if (!ActiveOptions.bRealtime || bBackfillRun || !IsCapturing())
	{
		return Demand;
	}
	Demand.RunToken = ActiveRunToken;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Recorder.IsValid())
		{
			Demand.RecordedFramesByPlayer.Add(FilmedClient.Player.Number, FilmedClient.Recorder->GetFedFrameCount());
		}
		if (ActiveOptions.bInputBurnIn)
		{
			Demand.ForcedPlayers.Add(FilmedClient.Player.Number);
		}
	}
	return Demand;
}

bool FPlayCheckBurstManager::IsWarmingUp(const uint64 RunToken) const
{
	// A recorder may skip frames with no warm-up count (FirstFrameCounter), so its first kept frame always decides.
	if (RunToken != ActiveRunToken || State != EPlayCheckBurstState::Capturing || (!ActiveOptions.bRealtime && ActiveOptions.WarmupFrames <= 0))
	{
		return false;
	}
	if (!ActiveOptions.bRealtime)
	{
		// The tick that discards the last warm-up frame requests nothing, and frame 0 is drawn and read some frames
		// after it is requested, so the warm-up lasts until a filmed player has a frame delivered.
		if (WarmupFramesRemaining > 0)
		{
			return true;
		}
		for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			if (FilmedClient.DeliveredFrameCount > 0)
			{
				return false;
			}
		}
		return true;
	}
	// A recorder counts its warm-up on the render thread and publishes only the frames it kept after it. As on the
	// screenshot path, the first recorder to keep a frame ends it: one whose window presents nothing (a minimized
	// window filmed with bShowUI) would otherwise hold every other player's run open.
	bool bAnyRecorder = false;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Recorder.IsValid())
		{
			bAnyRecorder = true;
			if (FilmedClient.Recorder->GetFedFrameCount() > 0)
			{
				return false;
			}
		}
	}
	return bAnyRecorder;
}

bool FPlayCheckBurstManager::RequestEnd(const uint64 RunToken)
{
	check(RunToken != 0);  // 0 is the null/idle sentinel; callers must pass a live token
	if (RunToken != ActiveRunToken)
	{
		// A stop that races its run's own end lands here, so this is not a fault.
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: RequestEnd called with stale token %llu (active=%llu)",
			RunToken, ActiveRunToken);
		return false;
	}

	// Idempotent re-entrancy: a script coroutine may resume and re-request the end after the state
	// machine has already advanced past Capturing on a prior tick. EVERY post-Capturing state is a
	// no-op rather than an error -- the run has already stopped, which is all the caller asked for.
	//
	// Completed/Failed matter as much as the in-progress states: the run holds ActiveRunToken until
	// its result is drained, so `capture.stop` on a finished-but-undrained run lands here. That is
	// reachable from the console with no unusual input whenever a scripted run's coroutine died before
	// consuming its result, and asserting on it took the whole editor down.
	if (State != EPlayCheckBurstState::Capturing)
	{
		UE_LOGF(LogPlayCheck, Verbose,
			"FPlayCheckBurstManager: RequestEnd token=%llu already past Capturing (state=%d) -- idempotent no-op",
			RunToken, static_cast<int32>(State));
		return true;
	}

	bEndRequested = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: RequestEnd token=%llu (requested=%d delivered=%d)",
		RunToken, RequestedFrameCount, PipelineClient().DeliveredFrameCount);
	return true;
}

bool FPlayCheckBurstManager::HasResult(const uint64 RunToken) const
{
	check(RunToken != 0);  // 0 is the null/idle sentinel; callers must pass a live token
	if (PendingResult.IsSet() && RunToken == ActiveRunToken)
	{
		return true;
	}
	return ParkedResults.ContainsByPredicate([RunToken](const FPlayCheckBurstResult& Parked)
	{
		return Parked.RunToken == RunToken;
	});
}

bool FPlayCheckBurstManager::TryConsumeResult(const uint64 RunToken, FPlayCheckBurstResult& OutResult)
{
	check(RunToken != 0);  // 0 is the null/idle sentinel; callers must pass a live token
	if (!PendingResult.IsSet() || RunToken != ActiveRunToken)
	{
		// A set-aside run: hand it over without touching whatever run is active now.
		const int32 ParkedIndex = ParkedResults.IndexOfByPredicate([RunToken](const FPlayCheckBurstResult& Parked)
		{
			return Parked.RunToken == RunToken;
		});
		if (ParkedIndex == INDEX_NONE)
		{
			return false;
		}
		OutResult = MoveTemp(ParkedResults[ParkedIndex]);
		ParkedResults.RemoveAt(ParkedIndex);
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: TryConsumeResult drained set-aside token=%llu success=%d reason=%ls frames=%d (%d still awaiting collection)",
			RunToken, OutResult.bSuccess ? 1 : 0, OutResult.FailureReason.IsEmpty() ? TEXT("none") : *OutResult.FailureReason,
			OutResult.FrameCount, ParkedResults.Num());
		return true;
	}

	OutResult = PendingResult.GetValue();
	PendingResult.Reset();
	ResetActiveRunState();
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: TryConsumeResult drained token=%llu success=%d frames=%d sheets=%d mp4_status=%ls",
		RunToken, OutResult.bSuccess ? 1 : 0, OutResult.FrameCount,
		OutResult.ContactSheetPaths.Num(), *OutResult.Mp4Status);
	return true;
}

void FPlayCheckBurstManager::Tick(const float /*DeltaTime*/)
{
	// A finished run publishes its result once the frame PNGs it does not keep are gone.
	if (FrameDelete.IsValid())
	{
		if (FrameDelete->Task.IsCompleted())
		{
			FinishFrameDelete();
		}
		return;
	}

	// Filming ended on the previous tick: what the compose and encode passes log is not the gameplay's.
	if (RunLog.IsValid() && !IsCapturing())
	{
		FinishRunLog();
	}
	else if (RunLog.IsValid())
	{
		// Folded every tick, so the shared capture's queue never fills on a long run.
		RunLog->Collect();
	}

	if (IsCapturing() && bThrottleOverrideEngaged)
	{
		ReassertFrameLimits();
	}

	// A realtime run reads every filmed world on every tick it records. This tick runs after GEngine->Tick has
	// ticked and drawn this engine frame and before GFrameCounter advances, so these are the readings the
	// screenshot path takes on this frame's draw; the present that shows this frame carries the same counter.
	// When the recorder stops, each still is given the readings of the frame its pixels were presented on.
	if (ActiveOptions.bRealtime && IsCapturing())
	{
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			if (FilmedClient.Recorder.IsValid() && FilmedClient.Recorder->IsRecording())
			{
				APlayerController* ViewingController = nullptr;
				FilmedClient.RealtimeReadingsByEngineFrame.Add(
					static_cast<int64>(GFrameCounter), UE::PlayCheck::ReadFrameReadings(FilmedClient.Player.World.Get(), ViewingController));
			}
		}
	}

	// A custom time step installed under a fixed-timestep run paces the engine from here on, so the run fails naming it.
	// The run's last frame is drawn after it stops asking for frames.
	if (const UEngineCustomTimeStep* const TimeStep = (IsCapturing() && bFixedTimestepEngaged) ? GEngine->GetCustomTimeStep() : nullptr)
	{
		const FString Detail = FString::Printf(TEXT("the custom time step %s was installed while the capture set the engine's fixed time step"),
			*TimeStep->GetClass()->GetName());
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: token=%llu -- %ls, so the run fails", ActiveRunToken, *Detail);
		AbortActiveRun(TEXT("custom_time_step_during_capture"), Detail);
		return;
	}

	if (State == EPlayCheckBurstState::Capturing)
	{
		// The window has painted the show-UI frames due on the last tick, so PlayCheck's overlays come back; one due on this
		// tick hides them again below. A frame its viewport did not draw on that paint would be drawn later with them in, so
		// it counts as not drawn, as a show-UI-off frame does once the screen messages come back.
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			if (FilmedClient.HiddenOverlays.IsValid())
			{
				MarkPendingFrameNotDrawn(FilmedClient, TEXT("in the engine frame after it was due"));
				FilmedClient.HiddenOverlays.Reset();
			}
		}

		// A filmed client switched to Headless draws no world from then on, so the run fails naming it.
		for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			const UGameViewportClient* const FilmedViewportClient = FilmedClient.Player.ViewportClient.Get();
			if (FilmedViewportClient != nullptr && FPlayCheckModule::GetRenderModes().GetMode(*FilmedViewportClient) == EPlayCheckRenderMode::Headless)
			{
				const FString Detail = FString::Printf(TEXT("player %d was switched to Headless (world rendering off) while it was filmed"),
					FilmedClient.Player.Number);
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: token=%llu -- %ls, so the run fails", ActiveRunToken, *Detail);
				AbortActiveRun(TEXT("headless_during_capture"), Detail);
				return;
			}
		}

		// An end requested since the last tick -- the module's auto-stop runs after this Tick, and a
		// script's stop() runs on the same ticker -- is honoured BEFORE another frame is requested.
		// Checking it only after the request filmed one frame past every stop.
		if (bEndRequested)
		{
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: end requested -- entering FlushingFrames without requesting another frame (requested=%d delivered=%d)",
				RequestedFrameCount, PipelineClient().DeliveredFrameCount);
			EnterFlushingFrames();
			return;
		}

		if (ActiveOptions.bRealtime)
		{
			// Realtime path: drain every recorder's queues (PNG frames + mp4 packets) each tick.
			// Nothing here flushes rendering, and the PNGs compress on worker tasks.
			// The module ticks the input display before this, so each recorder takes this tick's Deck.
			const FPlayCheckInputDisplay& InputDisplay = FPlayCheckModule::GetInputDisplay();
			int32 MostDelivered = 0;
			for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
			{
				if (FilmedClient.Recorder.IsValid())
				{
					FilmedClient.Recorder->Pump();
					FilmedClient.Recorder->UpdateDeck(InputDisplay.FindShownDeck(FilmedClient.Player.Number));
					FilmedClient.DeliveredFrameCount = FilmedClient.Recorder->GetDeliveredFrameFilenames().Num();
				}
				MostDelivered = FMath::Max(MostDelivered, FilmedClient.DeliveredFrameCount);
				// The recorder films its own frames, never through the draw the screenshot path resolves the controller on,
				// so the filmed player is resolved here: the manifest names the controller and pawn of the last tick filmed.
				if (const UWorld* const FilmedWorld = FilmedClient.Player.World.Get())
				{
					FilmedClient.Player.Controller = UE::PlayCheckScene::FindViewingPlayerController(*FilmedWorld);
					FilmedClient.PlayerRef = UE::PlayCheck::MakePlayerRef(FilmedClient.Player);
				}
			}
			RequestedFrameCount = MostDelivered;
		}
		else if (WarmupFramesRemaining > 0 || IsWarmupHeldForLightingSettle())
		{
			// Warm-up: advance the sim/render this frame but request no frame, so TSR/Lumen temporal history
			// converges before frame 0 (fixed timestep resets it on each hitch). Past its count it holds while a
			// lighting settle still runs.
			if (WarmupFramesRemaining == 0 && WarmupHoldStartSeconds == 0.0)
			{
				WarmupHoldStartSeconds = FPlatformTime::Seconds();
			}
			WarmupFramesRemaining = FMath::Max(0, WarmupFramesRemaining - 1);
			UE_LOGF(LogPlayCheck, Verbose,
				"FPlayCheckBurstManager: warm-up frame (%d remaining)", WarmupFramesRemaining);
		}
		else
		{
			// Filming starts while a settle still runs (the warm-up stopped waiting for it, or was not asked to).
			if (RequestedFrameCount == 0 && UE::PlayCheck::LightingSettle::IsActive() && !bLightingSettleWarned)
			{
				bLightingSettleWarned = true;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: filming starts while lighting still settles (%ls); frames rendered while it settles carry \"lighting_unsettled\" in manifest.json frame_timings[] -- judge lighting from the other frames (token %llu)",
					**UE::PlayCheck::LightingSettle::GetActiveReason(), ActiveRunToken);
			}
			// Every filmed viewport that draws at all drew the due frame in the engine frame that just ended, so the
			// messages come back here at the latest: one that draws nothing (minimized, zero-size) would otherwise keep
			// them off in every window until the run ends. A frame still due counts as not drawn, as at a flush, so a
			// later draw cannot read it with the messages back on.
			if (bScreenMessagesSuppressed)
			{
				for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
				{
					MarkPendingFrameNotDrawn(FilmedClient, TEXT("in the engine frame after it was due"));
				}
				RestoreScreenMessagesIfSuppressed();
			}
			SampleWorldTimeDilation(/*bFilmingTick=*/true);
			// Frames read back since the last tick are queued for writing, and frames whose PNG writes finished are delivered,
			// oldest first.
			HarvestWindowFrames(EWindowFrameHarvest::Harvest);
			HarvestRecorderFrames();
			HarvestFrameWrites(/*bWait=*/false);
			if (FramesUntilNextRequest <= 0)
			{
				// A frame is now DUE from every filmed client's next viewport draw, under one name in each
				// client's own directory. Nothing about it is sampled here: the module ticks after
				// GEngine->Tick, so the frame is drawn by the NEXT engine frame, and the clocks, the camera
				// and the pixels are all read there, from OnViewportRenderedCaptureFrame, against the world
				// those pixels depict. Every client is marked on the same tick and every PIE viewport is
				// drawn inside one engine frame, so all of them share the frame's engine_frame.
				const FString FrameFilename = BuildFrameFilename();
				for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
				{
					// A frame still due here was never drawn: the client's viewport skipped a whole engine
					// frame (minimized, zero-size). This is the one place that fires exactly once per such
					// frame, so it is attributed here rather than at the draw.
					MarkPendingFrameNotDrawn(FilmedClient, TEXT("before the next frame was due"));
					FilmedClient.PendingFrameFilename = FrameFilename;
				}
				if (bGpuRecorderRun)
				{
					// One time for every client's copy of the frame, so the clients' mp4s line up frame for frame.
					PendingFrameNumber = RequestedFrameCount;
					if (IsPlayCheckRecorderEvenlyTimed(ActiveOptions))
					{
						PendingFrameTimeHns = FPlayCheckSoftwareVideoSink::GetFrameTimeOnMp4Clock(RequestedFrameCount, RecorderFps);
					}
					else
					{
						const double DueSeconds = FPlatformTime::Seconds();
						if (RecorderFirstDueSeconds < 0.0)
						{
							RecorderFirstDueSeconds = DueSeconds;
							PendingFrameTimeHns = 0;
						}
						else
						{
							// The encoder tells its frames apart by the whole millisecond their times fall in.
							constexpr int64 MinStepHns = 20000;
							PendingFrameTimeHns = FMath::Max(static_cast<int64>((DueSeconds - RecorderFirstDueSeconds) * 1.0e7), PendingFrameTimeHns + MinStepHns);
						}
					}
				}
				if (!ActiveOptions.bShowUI)
				{
					SuppressScreenMessagesForDueFrame();
				}
				else if (FrameReader.IsValid() || (bGpuRecorderRun && FSlateApplication::IsInitialized()))
				{
					// The frame is read from the window's next present, so PlayCheck's own overlays are kept out of that
					// whole paint, not one redraw; the next tick puts them back.
					for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
					{
						if (const UGameViewportClient* const FilmedViewportClient = FilmedClient.Player.ViewportClient.Get())
						{
							FilmedClient.HiddenOverlays = MakeUnique<FPlayCheckOverlayRegistry::FScopedHideOverlays>(*FilmedViewportClient);
						}
					}
				}
				UE_LOGF(LogPlayCheck, Verbose,
					"FPlayCheckBurstManager: frame %d (%ls) is due from %d filmed viewport(s); first filmed viewport %p",
					RequestedFrameCount, *FrameFilename, FilmedClients.Num(), FilmedClients[0].Viewport);

				// The request half of the join diagnostic (cvar capture.JoinDiagnostics), and the ONLY
				// thing this site still reads a clock for -- which is why the reads live inside the cvar
				// test rather than outside it. Paired with the "join drawn" line the viewport handler
				// writes, it keeps the mechanism itself measurable: the gap between these two lines is the
				// one engine frame a due frame waits to be drawn.
				if (IsPlayCheckJoinDiagnosticsEnabled())
				{
					double RequestWorldElapsedTime = -1.0;
					int32 RequestWorldTickCounter = -1;
#if OBJECT_TRACE_ENABLED
					const UWorld* const CaptureWorld = FilmedClients[0].Player.World.Get();
					if (CaptureWorld != nullptr)
					{
						// Passing the world as the object is correct: UWorld::GetWorld() returns itself.
						RequestWorldElapsedTime = FObjectTrace::GetWorldElapsedTime(CaptureWorld);
						RequestWorldTickCounter =
							static_cast<int32>(FObjectTrace::GetObjectWorldTickCounter(CaptureWorld));
					}
#endif
					UE_LOGF(LogPlayCheck, Log,
						"FPlayCheckBurstManager: join request file=%ls clients=%d gframe=%llu world_elapsed_time=%.6f world_tick_counter=%d wall_clock_time=%.6f",
						*FrameFilename, FilmedClients.Num(), GFrameCounter, RequestWorldElapsedTime, RequestWorldTickCounter,
						FPlatformTime::Seconds());
				}

				++RequestedFrameCount;
				// Stride, not gap. The counter is spent by the ticks BETWEEN two requests, so
				// "every 1 render frame" must leave zero ticks to spend. Seeding it with the
				// interval itself skipped one extra tick at every stride, which made the default
				// capture every OTHER frame -- the per-frame world clock measured that directly
				// (0.0667s apart at fixed_fps=30, not 0.0333s), contradicting both the
				// documented "sim advances exactly 1/N per captured frame" contract and
				// playback_fps_used, so fixed-timestep footage played back at twice sim speed.
				FramesUntilNextRequest = FMath::Max(1, ActiveOptions.IntervalRenderFrames) - 1;
				UE_LOGF(LogPlayCheck, Verbose,
					"FPlayCheckBurstManager: requested frame %d as %ls (clocks, camera and pixels are taken on the draw that delivers it)",
					RequestedFrameCount, *FrameFilename);

				// A Fixed window ends on its exact frame count. The frame just requested is still
				// drawn by the next engine frame: IsCapturing() covers FlushingFrames, so it is kept.
				if (ActiveOptions.StopAfterFrames > 0 && RequestedFrameCount >= ActiveOptions.StopAfterFrames)
				{
					bEndRequested = true;
					UE_LOGF(LogPlayCheck, Log,
						"FPlayCheckBurstManager: frame target reached -- %d of %d frames requested (token %llu)",
						RequestedFrameCount, ActiveOptions.StopAfterFrames, ActiveRunToken);
				}
			}
			else
			{
				--FramesUntilNextRequest;
			}
		}

		if (bEndRequested)
		{
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: end requested -- entering FlushingFrames (requested=%d delivered=%d)",
				RequestedFrameCount, PipelineClient().DeliveredFrameCount);
			EnterFlushingFrames();
		}
		return;
	}

	if (State == EPlayCheckBurstState::FlushingFrames)
	{
		if (ActiveOptions.bRealtime)
		{
			// Stop detaches each present hook, flushes rendering, drains the tail to disk/mp4, and
			// finalizes the container -- all synchronously within this tick. Each client's mp4 outcome is
			// taken up as its own pipeline pass begins. Every draw already queued is filmed before the first recorder stops,
			// so every client's clip ends on the same engine frame.
			FlushRenderingCommands();
			int32 MostDelivered = 0;
			for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
			{
				if (FilmedClient.Recorder.IsValid())
				{
					StopRealtimeRecorder(FilmedClient);
				}
				else if (FilmedClient.RealtimeMp4Status.IsEmpty())
				{
					FilmedClient.RealtimeMp4Status = TEXT("skipped:no_encoder");
				}
				MostDelivered = FMath::Max(MostDelivered, FilmedClient.DeliveredFrameCount);
			}
			RequestedFrameCount = MostDelivered;
			// Held since Begin by a render-target recorder; nothing films a render target now.
			RestoreScreenMessagesIfSuppressed();
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: %d realtime recorder(s) stopped, at most %d stills each; transitioning to ComposingSheets (token %llu)",
				FilmedClients.Num(), MostDelivered, ActiveRunToken);
			EnterComposingSheets();
		}
		else
		{
			// Every PIE viewport is drawn once per engine frame, and at least one engine frame has passed
			// since the last frame became due, so a frame still due now was never drawn.
			for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
			{
				MarkPendingFrameNotDrawn(FilmedClient, TEXT("before the run ended"));
			}
			RestoreScreenMessagesIfSuppressed();
			// The last show-UI frame's window has painted it.
			RestoreHiddenOverlays();

			const int32 SettledBeforeHarvest = CountSettledFrames();
			HarvestWindowFrames(EWindowFrameHarvest::Harvest);
			HarvestRecorderFrames();
			HarvestFrameWrites(/*bWait=*/false);
			if (CountSettledFrames() != SettledBeforeHarvest)
			{
				FlushTicksSinceProgress = 0;
				FlushLastProgressSeconds = FPlatformTime::Seconds();
			}
			else
			{
				++FlushTicksSinceProgress;
			}
			if (!HasOutstandingFrames())
			{
				// Nothing is left to read, so this only unhooks the reader and stops the rings; a write they could still queue
				// is waited for.
				HarvestWindowFrames(EWindowFrameHarvest::StopAndWait);
				StopPacedRecorders();
				HarvestFrameWrites(/*bWait=*/true);
				int32 DeliveredTotal = 0;
				int32 MissingTotal = 0;
				int32 WritesWaitedForTotal = 0;
				for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
				{
					DeliveredTotal += FilmedClient.DeliveredFrameCount;
					MissingTotal += FilmedClient.MissingFrameFilenames.Num();
					WritesWaitedForTotal += FilmedClient.PngWritesWaitedFor;
				}
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckBurstManager: all %d requested frames settled over %d filmed client(s) -- %d delivered, %d missing, %d PNG writes waited for at the pending-write caps; transitioning to ComposingSheets (token %llu)",
					RequestedFrameCount, FilmedClients.Num(), DeliveredTotal, MissingTotal, WritesWaitedForTotal, ActiveRunToken);
				EnterComposingSheets();
			}
			else if (FlushTicksSinceProgress >= FlushStallTicks
				&& FPlatformTime::Seconds() - FlushLastProgressSeconds >= FlushStallSeconds)
			{
				// The PNG writes still running hold pixels already read back, so they are finished rather
				// than abandoned: waiting costs one compression, and a frame dropped here is lost for good. Frames already
				// copied on the GPU are waited for too; one whose window never presented it is listed missing.
				HarvestWindowFrames(EWindowFrameHarvest::StopAndWait);
				// A recorder's stop settles every frame it still holds: one no present took is listed missing.
				StopPacedRecorders();
				int32 WritesStillRunning = 0;
				for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
				{
					WritesStillRunning += FilmedClient.PendingPngWrites.Num();
				}
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: no frame settled for %d ticks and %.1f s -- waiting for the %d PNG write(s) still running, then composing (token %llu)",
					FlushTicksSinceProgress, FPlatformTime::Seconds() - FlushLastProgressSeconds, WritesStillRunning, ActiveRunToken);
				HarvestFrameWrites(/*bWait=*/true);
				EnterComposingSheets();
			}
		}
		return;
	}

	if (State == EPlayCheckBurstState::ComposingSheets)
	{
		// Order: compose FIRST, then stamp, then the mp4. The composer cuts its tiles from the
		// full-resolution PNGs, and when it ran after the stamp pass every tile carried the
		// six-line burn-in downscaled into an illegible smear beside the tile's own crisp F####
		// stamp -- and frame_difference_mean_abs measured those digits changing rather than the
		// scene. Composing from the clean frames gives the sheets and the overview only the stamp
		// drawn for them, and the index a floor that belongs to the footage. The full-resolution
		// PNGs and the mp4 encoded from them still carry the burn-in, because both stages run
		// after the stamp lands.
		//
		// The stamp is NEVER applied on a backfill. It writes in place on disk and DrawText darkens
		// its backing box over whatever was there, so a second pass over frames that already carry
		// a stamp destroys the readings burned into them -- and there is no copy of a pixel to
		// restore. Those frames already carry their own numbers from the run that produced them.
		//
		// The engine-global timing overrides are released FIRST. The stamp pass below spans many
		// ticks, and nothing in it needs the world: it decodes and re-encodes PNGs already on disk.
		// Left engaged until after it, a fixed-timestep run advanced the sim one extra fixed step per
		// tick after the capture had ended and a dilation run kept the world at slomo speed for the
		// whole pass. Both restores are idempotent through their engaged flags, so re-entering this
		// branch every tick is harmless.
		RestoreTimeDilationIfEngaged();
		RestoreFixedTimestepIfEngaged();

		// A realtime client's mp4 is its recorder's, finished when the recorders stopped. In a run filming several
		// players, a client whose encoder would not open or whose mp4 ended failed is failed, named, and fails the
		// run once every client's stills and sheets are written: one client silently falling back to stills is
		// the degradation a comparison across clients cannot afford. A single-player run keeps its warning.
		// A recorder run's mp4 is its recorder's too, and holds its only copy of most frames: a client whose mp4 did not come
		// out has no row left, and fails below as no_frames_delivered.
		if (UsesRecorders() && !bBackfillRun && Mp4StatusDuringRun.IsEmpty())
		{
			FPlayCheckFilmedClient& FilmedClient = PipelineClient();
			Mp4StatusDuringRun = FilmedClient.RealtimeMp4Status;
			Mp4ErrorDuringRun = FilmedClient.RealtimeMp4Error;
			Mp4NoteDuringRun = FilmedClient.RealtimeMp4Note;
			if (ActiveOptions.bRealtime && FilmedClients.Num() > 1 && Mp4StatusDuringRun != TEXT("ok") && Mp4StatusDuringRun != TEXT("skipped:no_frames"))
			{
				// The NVENC wording only for an encoder that refused to open; skipped:no_encoder alone means the
				// window never presented a frame, so no encoder was ever asked for.
				FString Mp4Cause;
				if (FilmedClient.bRealtimeEncoderFailedToOpen && Mp4ErrorDuringRun.IsEmpty())
				{
					Mp4Cause = TEXT("its NVENC session could not be opened");
					Mp4ErrorDuringRun = FString::Printf(TEXT("NVENC session could not be opened for player %d"), FilmedClient.Player.Number);
				}
				else if (Mp4StatusDuringRun == TEXT("skipped:no_encoder") && Mp4ErrorDuringRun.IsEmpty())
				{
					Mp4Cause = FString::Printf(TEXT("%s, so no encoder was opened"),
						FilmedClient.RealtimeNoFootageCause.IsEmpty() ? TEXT("its window presented no frame to record") : *FilmedClient.RealtimeNoFootageCause);
					Mp4ErrorDuringRun = MakePlayerFailureCause(FilmedClient.Player.Number, Mp4Cause);
				}
				else
				{
					Mp4Cause = Mp4ErrorDuringRun.IsEmpty() ? FString::Printf(TEXT("the realtime mp4 ended %s"), *Mp4StatusDuringRun) : Mp4ErrorDuringRun;
					Mp4ErrorDuringRun = MakePlayerFailureCause(FilmedClient.Player.Number, Mp4Cause);
				}
				UE_LOGF(LogPlayCheck, Error,
					"FPlayCheckBurstManager: token=%llu player %d's realtime mp4 is %ls -- %ls; its stills are kept and the run fails as realtime_encoder_failed",
					ActiveRunToken, FilmedClient.Player.Number, *Mp4StatusDuringRun, *Mp4ErrorDuringRun);
				Mp4StatusDuringRun = TEXT("failed");
				RealtimeEncoderFailedPlayers.AddUnique(FilmedClient.Player.Number);
				// A client with no still either already carries the fuller account of why it filmed nothing.
				if (FilmedClient.FailureCause.IsEmpty())
				{
					FilmedClient.FailureCause = MoveTemp(Mp4Cause);
				}
			}
		}

		// Once per run, on a worker task: it decodes and resizes every frame, which took seconds on the
		// game thread for a few hundred frames. This branch is re-entered every tick until it and the
		// stamp pass below land, and the composer must not run again on frames it has already cut
		// tiles from.
		// Stills None composes nothing. A backfill is asked for sheets, whatever the run was filmed with.
		if (!bSheetsComposed && !bBackfillRun && ActiveOptions.Stills == EPlayCheckBurstStills::None)
		{
			bSheetsComposed = true;
		}
		if (!bSheetsComposed)
		{
			// Rows whose pixels only the mp4 holds get their PNGs first: the composer reads frames as files.
			if (!PipelineClient().Mp4Stills.IsEmpty() && !PipelineClient().bMp4StillsWritten)
			{
				if (!Mp4StillsWrite.IsValid())
				{
					LaunchMp4Stills();
					return;
				}
				if (!Mp4StillsWrite->Task.IsCompleted())
				{
					return;
				}
				if (!CollectMp4Stills())
				{
					// Only a backfill: its manifest stays as filmed, every row with its mp4_frame, so a later backfill can
					// still write the frames back. Rewritten, it would keep rows for the frames written alone.
					check(bBackfillRun);
					UE_LOGF(LogPlayCheck, Error,
						"FPlayCheckBurstManager: token=%llu the frames of %ls could not all be written back from its mp4 -- %ls",
						ActiveRunToken, *PipelineClient().OutputDirectory, *Mp4StillsError);
					if (PipelineClient().FailureCause.IsEmpty())
					{
						PipelineClient().FailureCause = Mp4StillsError;
					}
					CompleteWithFailure(TEXT("stills_from_mp4_failed"), /*bWriteManifest=*/false);
					return;
				}
			}
			if (!SheetCompose.IsValid())
			{
				LaunchSheetCompose();
				return;
			}
			if (!SheetCompose->Task.IsCompleted())
			{
				return;
			}
			if (!CollectSheetCompose())
			{
				// A backfill keeps the filmed manifest, as an aborted one does: rewriting it would
				// replace the filmed mp4 status with this one, which the next backfill reads back.
				ResetComposedSheets();
				CompleteWithFailure(TEXT("contact_sheet_composition_failed"), !bBackfillRun);
				return;
			}
			bSheetsComposed = true;
		}

		// The Deck burned into the frames: after the sheets and the grid tiles are cut from the clean frames, so they
		// stay clean, and before the stamp pass, which composites it under the text. Rendered on the game
		// thread a batch per tick, returning between batches like the passes above. A backfill never burns in.
		if (!bBackfillRun && !AdvanceInputBurnIn())
		{
			return;
		}
		const bool bDeckOwed = InputBurnIn.IsValid() && InputBurnIn->StampDeck.Images.IsValid();

		if ((ActiveOptions.bTimecode || bDeckOwed) && !bBackfillRun)
		{
			// The pass decodes, draws into and re-encodes every full-resolution PNG, about a quarter
			// of a second each at 1080p. Run on the game thread one frame per tick, it held play at a
			// few frames a second for as long as the run had frames; it runs on worker tasks now.
			// State stays ComposingSheets while it does, so everything downstream -- the mp4 stage,
			// CompleteWithSuccess -- starts once it lands. The mp4 must NOT begin before then: the
			// encode reads the very files this pass rewrites.
			// A Realtime run whose stills exist only to cut its sheets from deletes them when it completes: not stamped.
			const bool bStillsOnlyForSheets = ActiveOptions.bRealtime && bRealtimeStillsFromMp4 && ActiveOptions.Stills == EPlayCheckBurstStills::Sheets;
			// A recorder run's stills stay as its mp4's frames are, unstamped, so frames written back from it match them.
			if (!bStampPassDone && (PipelineClient().CapturedFrameFilenames.IsEmpty() || bStillsOnlyForSheets || PipelineClient().bRecorderRows))
			{
				// A run stopped during warm-up, or one whose frames were all lost, has nothing to stamp;
				// it fails as no_frames_delivered just below, unless it is a realtime run whose mp4 landed.
				bStampPassDone = true;
			}
			if (!bStampPassDone)
			{
				if (!StampPass.IsValid())
				{
					LaunchStampPass();
					return;
				}
				if (!StampPass->Task.IsCompleted())
				{
					++StampWaitTickCount;
					return;
				}
				CollectStampPass();
			}
		}
		else if (ActiveOptions.bTimecode)
		{
			// A backfill never enters the stamp pass at all: this branch falls through to the mp4
			// stage and completes in the same tick. The pass is marked done only so the
			// bookkeeping reads as a finished pass rather than an unstarted one.
			bStampPassDone = true;
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: backfill -- the %d frames on disk keep the stamp they were written with; re-stamping would draw over it in place and the readings underneath are not recoverable",
				PipelineClient().CapturedFrameFilenames.Num());
		}

		// No still and no footage is not a capture, whatever ended it: a stop during warm-up, a deadline
		// that ran out before the first draw, every frame lost or never drawn by its viewport, or a realtime
		// run whose encoder never started. Completed as a success, it handed an awaiting caller an empty
		// result with nothing to look at.
		if (!bBackfillRun && PipelineClient().DeliveredFrameCount <= 0 && Mp4StatusDuringRun != TEXT("ok"))
		{
			if (Mp4StatusDuringRun.IsEmpty())
			{
				Mp4StatusDuringRun = TEXT("skipped:no_frames");
			}
			ResolvedPlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
			ResolvedPlaybackFpsUsed = ComputeRunPlaybackFps();
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: token=%llu delivered no frames and no footage (requested=%d missing=%d mp4_status=%ls) -- the capture failed",
				ActiveRunToken, RequestedFrameCount, PipelineClient().MissingFrameFilenames.Num(), *Mp4StatusDuringRun);
			CompleteWithFailure(TEXT("no_frames_delivered"), true);
			return;
		}

		// Realtime path: the mp4 was already muxed natively by the recorder (status set during
		// FlushingFrames). There is nothing to encode here, so complete.
		// A recorder run's too.
		if (UsesRecorders())
		{
			ResolvedPlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
			ResolvedPlaybackFpsUsed = ComputeRunPlaybackFps();
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: %ls mp4 path -- no in-process encode (mp4_status=%ls, frames=%d)",
				ActiveOptions.bRealtime ? TEXT("realtime") : TEXT("recorder"), *Mp4StatusDuringRun, PipelineClient().DeliveredFrameCount);
			CompleteWithSuccess();
			return;
		}

		// Now decide on mp4 step.
		ResolvedPlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
		ResolvedPlaybackFpsUsed = ComputePlaybackFps();

		// A backfill of a realtime run keeps the mp4 it was filmed with. Its PNGs are 1-in-N
		// stills, and encoding them would replace the real footage with a slideshow.
		//
		// Its filmed record is republished rather than re-derived: the status is kept as filmed (the
		// recorder leaves a file behind when its Finalize fails, so the file existing proves nothing),
		// except that a file now missing is reported as missing. The rate is the recorded one, which
		// ComputePlaybackFps cannot know. Builds before manifest v2's timing_mode fix labelled realtime
		// runs "dilation", so a filmed nvenc_h264 codec also marks one.
		//
		// So does a backfill whose frames were written back from the mp4: encoding them again would replace the footage
		// as filmed with a second generation of it. And a recorder run's, whose mp4 holds each frame at the time it was
		// filmed.
		if (bBackfillRun
			&& (ActiveTimingModeName == TEXT("realtime") || ReloadedFilmedMp4.Mp4CodecUsed == TEXT("nvenc_h264") || PipelineClient().bStillsFromMp4
				|| IsPlayCheckRecorderManifest(ReloadedManifestRoot)))
		{
			const FString RealtimeMp4Path = PipelineClient().OutputDirectory / FString::Printf(TEXT("%s.mp4"), *ActiveTag);
			const bool bMp4OnDisk = IFileManager::Get().FileExists(*RealtimeMp4Path);
			if (!bMp4OnDisk)
			{
				Mp4StatusDuringRun = TEXT("skipped:realtime_mp4_missing");
				// Its partial files are not the run's mp4, but may be all that is left of the footage.
				TArray<FString> PartialFilenames;
				IFileManager::Get().FindFiles(PartialFilenames, *(PipelineClient().OutputDirectory / TEXT("*.mp4")), true, false);
				PartialFilenames.Sort();
				TArray<FString> DescribedPartials;
				for (const FString& PartialFilename : PartialFilenames)
				{
					if (!IsPlayCheckPartialMp4Filename(PartialFilename, ActiveTag))
					{
						continue;
					}
					const FString PartialPath = PipelineClient().OutputDirectory / PartialFilename;
					const EPlayCheckMp4Contents Contents = ReadPlayCheckMp4Contents(PartialPath);
					if (Contents != EPlayCheckMp4Contents::NoFrame && Contents != EPlayCheckMp4Contents::Unreadable)
					{
						DescribedPartials.Add(FString::Printf(TEXT("%s (%s)"), *PartialPath, DescribePlayCheckMp4Contents(Contents)));
					}
				}
				if (!DescribedPartials.IsEmpty())
				{
					UE_LOGF(LogPlayCheck, Warning,
						"FPlayCheckBurstManager: backfill of a realtime run -- its mp4 %ls is missing, but recordings never published (cut short by a crash, or a Finalize or move that failed) hold footage: %ls (token %llu)",
						*RealtimeMp4Path, *FString::Join(DescribedPartials, TEXT(", ")), ActiveRunToken);
				}
			}
			else if (ReloadedFilmedMp4.Mp4Status.IsEmpty())
			{
				Mp4StatusDuringRun = TEXT("ok");
			}
			else
			{
				Mp4StatusDuringRun = ReloadedFilmedMp4.Mp4Status;
				Mp4ErrorDuringRun = ReloadedFilmedMp4.Mp4Error;
				Mp4NoteDuringRun = ReloadedFilmedMp4.Mp4Note;
			}
			Mp4CodecLabelOverride = ReloadedFilmedMp4.Mp4CodecUsed.IsEmpty() || ReloadedFilmedMp4.Mp4CodecUsed == TEXT("none")
				? FString(ActiveTimingModeName == TEXT("realtime") ? TEXT("nvenc_h264") : TEXT("h264_mf")) : ReloadedFilmedMp4.Mp4CodecUsed;
			if (ReloadedFilmedMp4.PlaybackFpsUsed > 0)
			{
				ResolvedPlaybackFpsUsed = ReloadedFilmedMp4.PlaybackFpsUsed;
			}
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: backfill of a run whose footage is its filmed mp4 -- %ls (%ls) is kept rather than re-encoded from its stills; filmed mp4_status=%ls, republished mp4_status=%ls codec=%ls playback_fps=%d (token %llu)",
				*RealtimeMp4Path, bMp4OnDisk ? TEXT("on disk") : TEXT("missing"),
				ReloadedFilmedMp4.Mp4Status.IsEmpty() ? TEXT("<absent>") : *ReloadedFilmedMp4.Mp4Status,
				*Mp4StatusDuringRun, *Mp4CodecLabelOverride, ResolvedPlaybackFpsUsed, ActiveRunToken);
			CompleteWithSuccess();
			return;
		}

		// Only a backfill reaches here with no frames; a live run without any has already failed above.
		if (PipelineClient().DeliveredFrameCount <= 0)
		{
			Mp4StatusDuringRun = TEXT("skipped:no_frames");
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: mp4 step skipped -- the run delivered no frames (token %llu)", ActiveRunToken);
			CompleteWithSuccess();
			return;
		}
		LaunchMp4Encode();  // transitions to EncodingMp4
		return;
	}

	if (State == EPlayCheckBurstState::EncodingMp4)
	{
		// The top-level stage of a run filming several players, after every client's own passes.
		if (CrossClientStage.IsValid())
		{
			if (!CrossClientStage->Task.IsCompleted())
			{
				return;
			}
			CollectCrossClientStage();
			const FString RunFailureReason = MakeMultiClientRunFailureReason();
			CompleteMultiClientRun(RunFailureReason.IsEmpty(), RunFailureReason);
			return;
		}
		check(Mp4Encode.IsValid());
		if (!Mp4Encode->Task.IsCompleted())
		{
			return;
		}

		const FPlayCheckMp4EncodeOutcome Outcome = Mp4Encode->Task.GetResult();
		// The mp4 just written, a backfill's re-encode included, is the one manifest.json's mp4_size describes.
		PipelineClient().Mp4Size = Outcome.bSuccess ? FIntPoint(Outcome.EncodedWidth, Outcome.EncodedHeight) : FIntPoint::ZeroValue;
		if (Outcome.bSuccess)
		{
			Mp4StatusDuringRun = TEXT("ok");
			Mp4NoteDuringRun = Outcome.Note;
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: mp4 written -- %d frames at %dx%d in %.2f s off the game thread (token %llu): %ls",
				Outcome.FramesWritten, Outcome.EncodedWidth, Outcome.EncodedHeight, Outcome.Seconds, ActiveRunToken,
				*Mp4Encode->Mp4Path);
		}
		else
		{
			Mp4StatusDuringRun = TEXT("failed");
			Mp4ErrorDuringRun = Outcome.Note.IsEmpty() ? Outcome.Error : Outcome.Error + TEXT("; ") + Outcome.Note;
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: mp4 encode failed after %d of %d frames (%.2f s, token %llu) -- soft-fail; PNGs and contact sheets still landed: %ls",
				Outcome.FramesWritten, Mp4Encode->FrameCount, Outcome.Seconds, ActiveRunToken, *Outcome.Error);
		}
		Mp4Encode.Reset();
		CompleteWithSuccess();  // bSuccess stays true; mp4_status records an encode failure
	}
}

uint64 FPlayCheckBurstManager::OnWorldTeardown(const UWorld* const TornDownWorld)
{
	check(TornDownWorld);
	if (State == EPlayCheckBurstState::Idle)
	{
		return 0;
	}

	// FWorldDelegates::OnWorldBeginTearDown fires for every world: a PlayCheck.World test world, an
	// editor preview, a client of a multi-client PIE session this run does not film. Only a world this
	// run films, or the authority whose dilation governs one it films, takes the run down with it. With no
	// world recorded at Begin there is nothing to match, so any play world's teardown is taken as this run's.
	const FPlayCheckFilmedClient* const FilmedClientTornDown = FilmedClients.FindByPredicate(
		[TornDownWorld](const FPlayCheckFilmedClient& FilmedClient)
		{
			return FilmedClient.Player.World.Get() == TornDownWorld;
		});
	// The world whose time dilation governs a filmed player -- the run's own authority, or another filmed
	// player's -- is one the run depends on. Any other world it slowed is not: an unfilmed client or
	// standalone world leaving the session takes its dilation with it, and its restore later finds nothing
	// to hand back.
	const bool bGoverningWorldTornDown = TornDownWorld == TimeDilationWorldAtBegin.Get()
		|| FilmedClients.ContainsByPredicate([TornDownWorld](const FPlayCheckFilmedClient& FilmedClient)
		{
			return FilmedClient.TimeDilationWorld.Get() == TornDownWorld;
		});
	const bool bRunDependsOnWorld = bRunWorldsRecorded
		? (FilmedClientTornDown != nullptr || bGoverningWorldTornDown)
		: (TornDownWorld->WorldType == EWorldType::PIE || TornDownWorld->WorldType == EWorldType::Game);
	TArray<FString> FilmedWorldNames;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		FilmedWorldNames.Add(DescribeWorld(FilmedClient.Player.World.Get()));
	}
	if (!bRunDependsOnWorld)
	{
		// Verbose once the run is finished, composing, encoding or a backfill: none depends on a world, and every
		// editor preview or thumbnail world torn down while an uncollected run waits would say so.
		if (State == EPlayCheckBurstState::Completed || State == EPlayCheckBurstState::Failed
			|| State == EPlayCheckBurstState::ComposingSheets || State == EPlayCheckBurstState::EncodingMp4 || bBackfillRun)
		{
			UE_LOGF(LogPlayCheck, Verbose,
				"FPlayCheckBurstManager: world '%ls' torn down; token=%llu (state=%ls) is not filming it", *DescribeWorld(TornDownWorld),
				ActiveRunToken, GetPlayCheckBurstStateName(State));
			return 0;
		}
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: world '%ls' torn down; token=%llu (state=%ls) films world(s) '%ls' and slows world '%ls', so it carries on",
			*DescribeWorld(TornDownWorld), ActiveRunToken, GetPlayCheckBurstStateName(State),
			*FString::Join(FilmedWorldNames, TEXT("', '")), *DescribeWorld(TimeDilationWorldAtBegin.Get()));
		return 0;
	}

	// A finished run is only waiting for its owner to collect it -- a Lua coroutine that has not
	// resumed yet, say -- and nothing of it depends on a world. Aborting it here rewrote a good
	// run's manifest as failed and turned its success into a world_teardown failure.
	if (State == EPlayCheckBurstState::Completed || State == EPlayCheckBurstState::Failed)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: world teardown with token=%llu finished (state=%ls) and awaiting collection -- left untouched",
			ActiveRunToken, GetPlayCheckBurstStateName(State));
		return 0;
	}

	// A backfill re-composes frames already on disk and needs no world at all; ending play mid
	// backfill must not cancel its encode or overwrite the filmed run's manifest with a failure. A live
	// run composing its sheets, stamping its frames or encoding its mp4 is the same: every frame is on
	// disk and none of those passes reads a world, so ending play -- capture.stop followed by stopping
	// PIE is the normal console workflow -- must not cost the run. The timing overrides are released
	// here, while the world is still valid, in case the first ComposingSheets tick has not run yet.
	if (bBackfillRun || State == EPlayCheckBurstState::ComposingSheets || State == EPlayCheckBurstState::EncodingMp4)
	{
		RestoreTimeDilationIfEngaged();
		RestoreFixedTimestepIfEngaged();
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: world teardown during %ls token=%llu (state=%ls) -- it needs no world, so it carries on",
			bBackfillRun ? TEXT("a backfill") : TEXT("the post-capture passes"), ActiveRunToken, GetPlayCheckBurstStateName(State));
		return 0;
	}

	// Which world ended the run. A run filming several players says so in its failure reason too, so a
	// reader knows which client left; a single-player run keeps the bare world_teardown it always reported.
	const FString TeardownDetail = FilmedClientTornDown != nullptr
		? FString::Printf(TEXT("player %d (%s) left the session"), FilmedClientTornDown->Player.Number, *DescribeWorld(TornDownWorld))
		: FString::Printf(TEXT("authority world %s, whose time dilation governs a filmed player, was torn down"), *DescribeWorld(TornDownWorld));
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: world '%ls' torn down while token=%llu films it -- %ls, so the run is aborted",
		*DescribeWorld(TornDownWorld), ActiveRunToken, *TeardownDetail);
	return AbortActiveRun(TEXT("world_teardown"), FilmedClients.Num() > 1 ? TeardownDetail : FString());
}

uint64 FPlayCheckBurstManager::AbortForShutdown()
{
	if (State == EPlayCheckBurstState::Idle)
	{
		return 0;
	}
	return AbortActiveRun(TEXT("module_shutdown"));
}

uint64 FPlayCheckBurstManager::AbortActiveRun(const TCHAR* const Reason, const FString& Detail)
{
	check(State != EPlayCheckBurstState::Idle);
	// The log summary closes before the abort's own warnings (frames not drawn, stopping the run), which are not the gameplay's.
	FinishRunLog();
	const uint64 AbortedToken = ActiveRunToken;
	const FString FailureReason = Detail.IsEmpty() ? FString(Reason) : FString::Printf(TEXT("%s: %s"), Reason, *Detail);
	// A result this abort completes is set aside before it returns, so nothing it deletes may be left to a later tick.
	const TGuardValue<bool> AbortScope(bAbortingRun, true);

	// The run had finished and was only deleting the frame PNGs it does not keep.
	if (FrameDelete.IsValid())
	{
		FrameDelete->Task.Wait();
		FinishFrameDelete();
	}

	// A finished run has nothing left to abort; its existing result is what its owner is owed.
	if (State == EPlayCheckBurstState::Completed || State == EPlayCheckBurstState::Failed)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls with token=%llu finished but never collected -- setting its own result aside",
			Reason, AbortedToken);
		ParkPendingResult();
		ResetActiveRunState();
		return AbortedToken;
	}

	// A run still collecting frames: a frame still due will never be drawn now, and every PNG write in
	// flight holds pixels already read back, so it is finished rather than abandoned and the abort's
	// manifest lists exactly the frames on disk.
	if (IsCapturing())
	{
		bLightingRecipeSuppressedAtEnd = UE::PlayCheck::LightingSettle::IsRecipeSuppressed();
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			MarkPendingFrameNotDrawn(FilmedClient, TEXT("before the run was aborted"));
		}
		RestoreScreenMessagesIfSuppressed();
		RestoreHiddenOverlays();
		// Frames already read back are written; one still on the GPU or never presented is listed missing, without waiting.
		HarvestWindowFrames(EWindowFrameHarvest::Stop);
		// A recorder finishes its mp4 with the frames it took, so the abort's manifest lists the frames that mp4 holds.
		StopPacedRecorders();
		HarvestFrameWrites(/*bWait=*/true);
	}

	// Stills being written from the mp4 stop at their next frame. What they wrote is deleted and their rows forgotten
	// below, so the abort's manifest, or the one a backfill leaves as filmed, lists the frames on disk.
	if (Mp4StillsWrite.IsValid())
	{
		const double WaitStartSeconds = FPlatformTime::Seconds();
		Mp4StillsWrite->bCancelRequested->store(true, std::memory_order_relaxed);
		// Set first: Wait() may run a task that has not started on this thread, and it then returns before it opens the mp4.
		Mp4StillsWrite->Task.Wait();
		const bool bStillsKept = CollectMp4Stills();
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls while stills were written from the mp4 -- waited %.1f ms for the pass to stop, %ls",
			Reason, (FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0,
			bStillsKept && PipelineClient().bMp4StillsWritten ? TEXT("which had finished") : TEXT("and what it wrote is deleted"));
	}

	// Finish the stamp pass rather than discard it. Only module shutdown reaches here mid-pass (a world
	// teardown lets ComposingSheets carry on). The pass writes to files already on disk and needs no
	// world, so waiting for it costs one blocking wait; abandoning it leaves frames permanently without
	// their burn-in, because a Postprocess() backfill refuses to re-stamp.
	//
	// The sheets are composed first when shutdown lands before the first ComposingSheets tick, keeping
	// Tick's order: a backfill composing from frames that already carry the burn-in smears it into every
	// tile. If they cannot be composed the frames are left clean for a backfill to compose from instead.
	//
	// A compose already in flight writes the run's sheet records, so it is waited for whatever else this
	// abort does, before anything below reads or resets them.
	bool bComposeFailed = false;
	if (SheetCompose.IsValid())
	{
		const double WaitStartSeconds = FPlatformTime::Seconds();
		SheetCompose->Task.Wait();
		bSheetsComposed = CollectSheetCompose();
		bComposeFailed = !bSheetsComposed;
		if (bComposeFailed)
		{
			ResetComposedSheets();
		}
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls mid compose -- waited %.1f ms for it, ok=%d (%d sheets)",
			Reason, (FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0, bSheetsComposed ? 1 : 0, ComposedSheetFilenames.Num());
	}
	// No still is written from an mp4 after this, for this client or one whose turn never came.
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		ForgetUnwrittenMp4Stills(FilmedClient);
	}
	// Owed for the timecode, or for a Deck already rendered (a pass Tick launched for the Deck alone is in flight then).
	const bool bDeckOwed = InputBurnIn.IsValid() && InputBurnIn->StampDeck.Images.IsValid();
	// Never for a recorder run: its stills take no stamp, and its sheets are cut from its mp4, not on this thread.
	const bool bStampPassOwed = State == EPlayCheckBurstState::ComposingSheets && (ActiveOptions.bTimecode || bDeckOwed) && !bBackfillRun
		&& !bStampPassDone && !PipelineClient().CapturedFrameFilenames.IsEmpty() && !bComposeFailed && !PipelineClient().bRecorderRows;
	// Tick launches a pass only when it is owed, so one in flight always is: it is waited for below, never left running.
	check(!StampPass.IsValid() || bStampPassOwed);
	if (bStampPassOwed && !bSheetsComposed)
	{
		SheetGlyphAtlas = GetStampGlyphAtlas();
		bSheetsComposed = ComposeContactSheetsNative(FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper")));
		if (!bSheetsComposed)
		{
			ResetComposedSheets();
		}
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls before the sheets were composed -- composed them now ok=%d (%d sheets)%ls",
			Reason, bSheetsComposed ? 1 : 0, ComposedSheetFilenames.Num(),
			bSheetsComposed ? TEXT("") : TEXT("; the frames are left unstamped so a backfill composes clean sheets"));
	}
	if (bStampPassOwed && bSheetsComposed)
	{
		const bool bWasInFlight = StampPass.IsValid();
		const double WaitStartSeconds = FPlatformTime::Seconds();
		if (!bWasInFlight)
		{
			LaunchStampPass();
		}
		StampPass->Task.Wait();
		CollectStampPass();
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls %ls -- waited %.1f ms for it to finish so the run stays recoverable by a backfill",
			Reason, bWasInFlight ? TEXT("mid stamp pass") : TEXT("before the stamp pass"),
			(FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0);
	}

	UE_LOGF(LogPlayCheck, Warning,
		"FPlayCheckBurstManager: %ls while state=%ls token=%llu backfill=%d (stamp pass %ls, %d frames) -- stopping the in-flight run",
		Reason, GetPlayCheckBurstStateName(State), ActiveRunToken, bBackfillRun ? 1 : 0,
		bStampPassDone ? TEXT("done") : TEXT("not run"), PipelineClient().CapturedFrameFilenames.Num());

	// The top-level stage of a run filming several players runs after every client's manifest is written. Its
	// combined.mp4 encode is asked to stop, as a client's is below, and waited for; a stage that had already
	// finished is collected, and the run completes as what it was.
	if (CrossClientStage.IsValid())
	{
		const double WaitStartSeconds = FPlatformTime::Seconds();
		CrossClientStage->bCancelRequested->store(true);
		CrossClientStage->Task.Wait();
		CollectCrossClientStage();
		const bool bCancelled = CrossClientRecord.CombinedMp4Status == TEXT("aborted");
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls asked the cross-client stage of token=%llu to stop; waited %.1f ms -- combined.mp4 %ls",
			Reason, AbortedToken, (FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0,
			bCancelled ? TEXT("was cancelled") : TEXT("had already concluded"));
		const FString EarlierFailureReason = MakeMultiClientRunFailureReason();
		if (bCancelled)
		{
			CrossClientRecord.CombinedMp4Status = FString::Printf(TEXT("aborted:%s"), Reason);
			CompleteMultiClientRun(false, EarlierFailureReason.IsEmpty()
				? FailureReason
				: FString::Printf(TEXT("%s; earlier: %s"), *FailureReason, *EarlierFailureReason));
		}
		else
		{
			CompleteMultiClientRun(EarlierFailureReason.IsEmpty(), EarlierFailureReason);
		}
		ParkPendingResult();
		ResetActiveRunState();
		return AbortedToken;
	}

	// The encode task holds no reference to this manager, but it is still writing the run's mp4:
	// ask it to stop and wait, so it has deleted its partial file before the manifest below is
	// written. It checks the flag before every frame, so the wait is at most one frame. An encode that
	// had already concluded -- finished, or failed on its own -- was not stopped by this abort, so the
	// run completes as what it was: its manifest is written, a backfill's included, and its result is
	// set aside like any finished run's.
	if (Mp4Encode.IsValid())
	{
		const double WaitStartSeconds = FPlatformTime::Seconds();
		Mp4Encode->bCancelRequested->store(true);
		Mp4Encode->Task.Wait();
		const FPlayCheckMp4EncodeOutcome Outcome = Mp4Encode->Task.GetResult();
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls asked the mp4 encode of %ls to stop; waited %.1f ms -- it %ls after %d of %d frames%ls%ls",
			Reason, *Mp4Encode->Mp4Path, (FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0,
			Outcome.bSuccess ? TEXT("had already finished") : (Outcome.bCancelled ? TEXT("was cancelled") : TEXT("had already failed")),
			Outcome.FramesWritten, Mp4Encode->FrameCount, Outcome.Error.IsEmpty() ? TEXT("") : TEXT(": "), *Outcome.Error);
		Mp4Encode.Reset();
		if (!Outcome.bCancelled)
		{
			// As the EncodingMp4 tick sets it: the mp4 just written, a backfill's re-encode included, is the one
			// mp4_size describes.
			PipelineClient().Mp4Size = Outcome.bSuccess ? FIntPoint(Outcome.EncodedWidth, Outcome.EncodedHeight) : FIntPoint::ZeroValue;
			Mp4StatusDuringRun = Outcome.bSuccess ? TEXT("ok") : TEXT("failed");
			Mp4ErrorDuringRun = Outcome.bSuccess ? FString() : (Outcome.Note.IsEmpty() ? Outcome.Error : Outcome.Error + TEXT("; ") + Outcome.Note);
			Mp4NoteDuringRun = Outcome.bSuccess ? Outcome.Note : FString();
			if (FilmedClients.Num() > 1)
			{
				// This client's encode finished; the clients after it never ran their passes, so the run
				// as a whole did not.
				AbortMultiClientRun(FailureReason);
			}
			else
			{
				CompleteWithSuccess();
			}
			ParkPendingResult();
			ResetActiveRunState();
			return AbortedToken;
		}
	}

	// Land a manifest before the state goes away. The documented way to wait for a capture is to
	// wait for its manifest, and this path used to write none and signal nothing -- so a poller
	// waited forever on a run that had already been abandoned. Observed in Lyra, whose front end
	// travels to a new map mid-capture: the run directory held frames, a contact sheet and a
	// half-written mp4, and no manifest ever appeared. A capture that cannot finish has to say so
	// in the same place a capture that finishes says so.
	//
	// A backfill is the exception: its manifest already describes a successfully filmed run, and the
	// frames it re-composes are untouched, so an abort must not rewrite that record as a failure.
	//
	// A realtime run's frame list lives in the recorder until it stops, so it is stopped first: the
	// reset below would stop it anyway, but after the manifest, which then listed frames: [] beside a
	// non-zero delivered_frames and was refused by any later Postprocess.
	if (ActiveOptions.bRealtime)
	{
		for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			if (!FilmedClient.Recorder.IsValid())
			{
				continue;
			}
			StopRealtimeRecorder(FilmedClient);
			// Rows whose stills would have come from the mp4 are not frames an aborted run asked for.
			ForgetUnwrittenMp4Stills(FilmedClient);
			RequestedFrameCount = FMath::Max(RequestedFrameCount, FilmedClient.DeliveredFrameCount);
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %ls stopped player %d's realtime recorder before the abort manifest -- %d frames, recorder mp4_status=%ls (token %llu)",
				Reason, FilmedClient.Player.Number, FilmedClient.DeliveredFrameCount, *FilmedClient.RealtimeMp4Status, ActiveRunToken);
		}
	}
	// The abort names what stopped the run, not why a client had nothing by then; that goes into its result and manifest too.
	RecordNoFootageCauses();
	// No recorder or frame request is left to read the viewports at the capture's size.
	RestoreViewportSizes(Reason);
	// A recorder run's rows are frames of the mp4 its recorder just finished, so that mp4 is published with them.
	if (Mp4StatusDuringRun.IsEmpty() && PipelineClient().bRecorderRows && PipelineClient().RealtimeMp4Status == TEXT("ok"))
	{
		Mp4StatusDuringRun = PipelineClient().RealtimeMp4Status;
		Mp4NoteDuringRun = PipelineClient().RealtimeMp4Note;
	}
	if (Mp4StatusDuringRun.IsEmpty())
	{
		Mp4StatusDuringRun = FString::Printf(TEXT("aborted:%s"), Reason);
	}
	// A run filming several players ends here with every client, rather than going on to the next client's
	// passes as a client's own failure does. A backfill always has one client.
	if (FilmedClients.Num() > 1)
	{
		AbortMultiClientRun(FailureReason);
	}
	else
	{
		CompleteWithFailure(FailureReason, !bBackfillRun);
	}

	// Set aside before the reset below discards it: the owner of this token -- a watcher, or a Lua
	// coroutine waiting in mi.capture_end -- has no other way to learn that its run is gone.
	ParkPendingResult();
	ResetActiveRunState();
	return AbortedToken;
}

FString FPlayCheckBurstManager::BuildFrameFilename() const
{
	return FString::Printf(TEXT("%s_%s_frame_%04d.png"), *ActiveTag, *ActiveRunTimestamp, RequestedFrameCount);
}

void FPlayCheckBurstManager::EnterFlushingFrames()
{
	State = EPlayCheckBurstState::FlushingFrames;
	FlushTicksSinceProgress = 0;
	FlushLastProgressSeconds = FPlatformTime::Seconds();
}

// One compose input: a Fixed or Dilation run, read from its manifest.json.
struct FPlayCheckComposeInputRun
{
	FString RunDirectory;
	TArray<FString> FramePaths;
	int32 Fps = 0;
	int32 Width = 0;
	int32 Height = 0;
	// The output frames this input fills at the output rate: max(1, round(N * OutputFps / Fps)).
	int32 OutputFrameCount = 0;
};

// The rates a compose input may declare. The output takes the first input's rate and every other
// input is resampled to it, so an absurd rate would multiply one input's frame count without bound.
static constexpr int32 MinPlayCheckComposeFps = 1;
static constexpr int32 MaxPlayCheckComposeFps = FPlayCheckBurstOptions::MaxFps;

// Resolve one compose input to its run: the frames manifest.json lists (in listed order, truncated to
// delivered_frames), the playback rate it was encoded at, and frame 0's size from a header-only read.
// False, with a reason naming the input and the problem, for anything compose cannot re-encode.
static bool ReadPlayCheckComposeInputRun(IImageWrapperModule& ImageWrapperModule, const FString& Input,
	FPlayCheckComposeInputRun& OutRun, FString& OutError)
{
	if (Input.EndsWith(TEXT(".mp4"), ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(
			TEXT("input %s is an .mp4; compose re-encodes from a run's PNG frames and does not decode video, so pass the run directory that holds its manifest.json"),
			*Input);
		return false;
	}

	OutRun.RunDirectory = FPaths::ConvertRelativePathToFull(Input);
	FPaths::NormalizeDirectoryName(OutRun.RunDirectory);
	const FString ManifestPath = OutRun.RunDirectory / TEXT("manifest.json");
	FString ManifestText;
	if (!IFileManager::Get().DirectoryExists(*OutRun.RunDirectory) || !FFileHelper::LoadFileToString(ManifestText, *ManifestPath))
	{
		OutError = FString::Printf(TEXT("input %s is not a capture run directory: it holds no readable manifest.json"), *Input);
		return false;
	}
	TSharedPtr<FJsonObject> Manifest;
	const TSharedRef<TJsonReader<>> ManifestReader = TJsonReaderFactory<>::Create(ManifestText);
	if (!FJsonSerializer::Deserialize(ManifestReader, Manifest) || !Manifest.IsValid())
	{
		OutError = FString::Printf(TEXT("%s does not parse as a JSON object"), *ManifestPath);
		return false;
	}

	TArray<FString> ClientFolders;
	if (FindPlayCheckClientFolders(Manifest, ClientFolders))
	{
		OutError = FString::Printf(
			TEXT("input %s is a run that filmed several players, whose frames are in its client folders -- compose those instead: %s"),
			*Input, *FString::Join(ClientFolders, TEXT(", ")));
		return false;
	}

	FString TimingMode;
	Manifest->TryGetStringField(TEXT("timing_mode"), TimingMode);
	if (TimingMode == TEXT("realtime"))
	{
		OutError = FString::Printf(
			TEXT("input %s is a realtime run: its PNGs are 1-in-N stills rather than footage, and its footage exists only in its filmed mp4, which compose does not decode; compose Fixed or Dilation runs"),
			*Input);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* FrameValues = nullptr;
	if (!Manifest->TryGetArrayField(TEXT("frames"), FrameValues))
	{
		OutError = FString::Printf(TEXT("%s has no frames[] array"), *ManifestPath);
		return false;
	}
	int32 FrameCount = FrameValues->Num();
	int32 DeliveredFrames = 0;
	if (Manifest->TryGetNumberField(TEXT("delivered_frames"), DeliveredFrames))
	{
		FrameCount = FMath::Clamp(DeliveredFrames, 0, FrameCount);
	}
	// Re-encoding the stills a recorder run kept would play every few frames as the whole run.
	if (IsPlayCheckRecorderManifest(Manifest) && FrameValues->Num() < DeliveredFrames)
	{
		OutError = FString::Printf(
			TEXT("input %s keeps a PNG of %d of its %d frames, the rest being in its mp4 alone; Postprocess it first, which writes them back from the mp4, then compose it"),
			*Input, FrameValues->Num(), DeliveredFrames);
		return false;
	}
	if (FrameCount == 0)
	{
		FString FilmedStills;
		OutError = Manifest->TryGetStringField(TEXT("stills"), FilmedStills) && (FilmedStills == TEXT("sheets") || FilmedStills == TEXT("none"))
			? FString::Printf(
				TEXT("input %s was filmed with stills=%s and keeps no frame PNG to re-encode; Postprocess it first, which writes its frames back from its mp4, then compose it"),
				*Input, *FilmedStills)
			: FString::Printf(TEXT("%s lists no frames"), *ManifestPath);
		return false;
	}
	for (int32 FrameIndex = 0; FrameIndex < FrameCount; ++FrameIndex)
	{
		// A bare filename only: a manifest entry must not reach outside its own run directory.
		FString FrameName;
		const TSharedPtr<FJsonValue>& FrameValue = (*FrameValues)[FrameIndex];
		if (!FrameValue.IsValid() || !FrameValue->TryGetString(FrameName) || FrameName.IsEmpty()
			|| FPaths::GetCleanFilename(FrameName) != FrameName)
		{
			OutError = FString::Printf(TEXT("%s frames[%d] is not a frame filename inside the run directory"), *ManifestPath, FrameIndex);
			return false;
		}
		OutRun.FramePaths.Add(OutRun.RunDirectory / FrameName);
	}

	int32 PlaybackFps = 0;
	int32 FixedFps = 0;
	if (Manifest->TryGetNumberField(TEXT("playback_fps_used"), PlaybackFps) && PlaybackFps > 0)
	{
		OutRun.Fps = PlaybackFps;
	}
	else if (TimingMode == TEXT("fixed") && Manifest->TryGetNumberField(TEXT("fixed_fps"), FixedFps) && FixedFps > 0)
	{
		// Real time, as ComputePlaybackFps derives it for a run that kept one tick in every few.
		int32 IntervalRenderFrames = 1;
		Manifest->TryGetNumberField(TEXT("interval_render_frames"), IntervalRenderFrames);
		OutRun.Fps = FMath::Max(1, FMath::RoundToInt(static_cast<double>(FixedFps) / FMath::Max(1, IntervalRenderFrames)));
	}
	else
	{
		OutRun.Fps = 30;
	}
	if (OutRun.Fps < MinPlayCheckComposeFps || OutRun.Fps > MaxPlayCheckComposeFps)
	{
		OutError = FString::Printf(TEXT("%s declares %d fps, outside the %d..%d compose accepts"), *ManifestPath, OutRun.Fps,
			MinPlayCheckComposeFps, MaxPlayCheckComposeFps);
		return false;
	}

	TArray<uint8> FirstFrameData;
	if (!FFileHelper::LoadFileToArray(FirstFrameData, *OutRun.FramePaths[0]))
	{
		OutError = FString::Printf(TEXT("frame 0 of %s is missing: %s"), *Input, *OutRun.FramePaths[0]);
		return false;
	}
	const TSharedPtr<IImageWrapper> HeaderReader = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
	check(HeaderReader.IsValid());
	// The same size bound every other decode here applies, before the size is narrowed to int32 and used
	// in the output geometry.
	if (!HeaderReader->SetCompressed(FirstFrameData.GetData(), FirstFrameData.Num()))
	{
		OutError = FString::Printf(TEXT("frame 0 of %s is not a readable PNG: %s"), *Input, *OutRun.FramePaths[0]);
		return false;
	}
	if (!IsUsablePlayCheckPngSize(HeaderReader->GetWidth(), HeaderReader->GetHeight()))
	{
		OutError = FString::Printf(TEXT("frame 0 of %s claims %lldx%lld, which no frame buffer can hold: %s"),
			*Input, HeaderReader->GetWidth(), HeaderReader->GetHeight(), *OutRun.FramePaths[0]);
		return false;
	}
	OutRun.Width = static_cast<int32>(HeaderReader->GetWidth());
	OutRun.Height = static_cast<int32>(HeaderReader->GetHeight());
	return true;
}

// Serves each compose input's frames at the output rate and at that input's target size, decoding a
// source frame only when the mapped index changes, so a held or repeated frame is not decoded again.
// Output frame k of input i shows source frame min(N_i - 1, floor(k * Fps_i / OutputFps)).
struct FPlayCheckComposeFrameSource
{
	TArray<FPlayCheckComposeInputRun> Runs;
	int32 OutputFps = 0;
	IImageWrapperModule* ImageWrapperModule = nullptr;
	TArray<int32> CachedSourceIndices;
	TArray<TArray<FColor>> CachedPixels;
	TArray<FColor> DecodedPixels;

	bool Fetch(const int32 InputIndex, const int32 LocalFrameIndex, const int32 TargetWidth, const int32 TargetHeight, FString& OutError)
	{
		const FPlayCheckComposeInputRun& Run = Runs[InputIndex];
		const int32 SourceIndex = static_cast<int32>(FMath::Min(
			static_cast<int64>(Run.FramePaths.Num() - 1), static_cast<int64>(LocalFrameIndex) * Run.Fps / OutputFps));
		if (CachedSourceIndices[InputIndex] == SourceIndex)
		{
			return true;
		}

		int32 SourceWidth = 0;
		int32 SourceHeight = 0;
		if (!DecodePlayCheckPngToBgra(*ImageWrapperModule, Run.FramePaths[SourceIndex], DecodedPixels, SourceWidth, SourceHeight, OutError))
		{
			return false;
		}
		TArray<FColor>& TargetPixels = CachedPixels[InputIndex];
		if (SourceWidth == TargetWidth && SourceHeight == TargetHeight)
		{
			Swap(TargetPixels, DecodedPixels);
		}
		else
		{
			TargetPixels.SetNumUninitialized(TargetWidth * TargetHeight);
			const FImageView SourceView(DecodedPixels.GetData(), SourceWidth, SourceHeight, EGammaSpace::sRGB);
			const FImageView TargetView(TargetPixels.GetData(), TargetWidth, TargetHeight, EGammaSpace::sRGB);
			FImageCore::ResizeImage(SourceView, TargetView);
		}
		CachedSourceIndices[InputIndex] = SourceIndex;
		return true;
	}
};

FPlayCheckComposeResult FPlayCheckBurstManager::Compose(const TArray<FString>& Inputs, const FString& Mode,
	const FString& OutputPathIn)
{
	FPlayCheckComposeResult Out;
	Out.Mode = Mode;
	Out.Status = TEXT("failed");
	const auto Refuse = [&Out](const FString& Reason) -> FPlayCheckComposeResult
	{
		Out.FailureReason = Reason;
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::Compose: refused %ls -- %ls", *Out.Mode, *Reason);
		return Out;
	};

	const bool bSideBySide = Mode == TEXT("sidebyside");
	if (!bSideBySide && Mode != TEXT("reel"))
	{
		return Refuse(FString::Printf(TEXT("mode must be reel or sidebyside, got '%s'"), *Mode));
	}
	if (Inputs.Num() < 2)
	{
		return Refuse(FString::Printf(TEXT("need at least 2 inputs, got %d"), Inputs.Num()));
	}
	if (bSideBySide && Inputs.Num() != 2)
	{
		return Refuse(FString::Printf(TEXT("sidebyside needs exactly 2 inputs, got %d"), Inputs.Num()));
	}

	IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	FPlayCheckComposeFrameSource FrameSource;
	for (const FString& Input : Inputs)
	{
		FPlayCheckComposeInputRun Run;
		FString ReadError;
		if (!ReadPlayCheckComposeInputRun(ImageWrapperModule, Input, Run, ReadError))
		{
			return Refuse(ReadError);
		}
		Out.InputsUsed.Add(Run.RunDirectory);
		FrameSource.Runs.Add(MoveTemp(Run));
	}

	const int32 OutputFps = FrameSource.Runs[0].Fps;
	for (FPlayCheckComposeInputRun& Run : FrameSource.Runs)
	{
		// Counted wide first: the frame count comes from a manifest and the rate ratio can reach 240.
		const int64 WideRunOutputFrameCount = FMath::Max<int64>(1,
			FMath::RoundToInt64(static_cast<double>(Run.FramePaths.Num()) * OutputFps / Run.Fps));
		if (WideRunOutputFrameCount > MAX_int32)
		{
			return Refuse(FString::Printf(TEXT("input %s would fill %lld output frames at %d fps, beyond what one encode can hold"),
				*Run.RunDirectory, WideRunOutputFrameCount, OutputFps));
		}
		Run.OutputFrameCount = static_cast<int32>(WideRunOutputFrameCount);
	}

	// Reel: every input at the first input's size, one after another. Side-by-side: the second input
	// scaled to the first's height beside it, as long as the longer of the two.
	// Sized in int64 and checked before anything is narrowed: two widths that each fit an int32 can sum
	// past it, and a tall left input can scale the right one past it.
	const int64 WideLeftWidth = FrameSource.Runs[0].Width;
	const int64 WideOutputHeight = FrameSource.Runs[0].Height;
	int64 WideRightWidth = 0;
	int64 OutputFrameCount = 0;
	if (bSideBySide)
	{
		const FPlayCheckComposeInputRun& Right = FrameSource.Runs[1];
		WideRightWidth = FMath::Max<int64>(1, FMath::RoundToInt64(static_cast<double>(Right.Width) * WideOutputHeight / Right.Height));
		OutputFrameCount = FMath::Max(FrameSource.Runs[0].OutputFrameCount, Right.OutputFrameCount);
	}
	else
	{
		for (const FPlayCheckComposeInputRun& Run : FrameSource.Runs)
		{
			OutputFrameCount += Run.OutputFrameCount;
		}
	}
	const int64 WideOutputWidth = WideLeftWidth + WideRightWidth;
	if (!IsUsablePlayCheckPngSize(WideOutputWidth, WideOutputHeight) || OutputFrameCount > MAX_int32)
	{
		return Refuse(FString::Printf(TEXT("the composed output would be %lldx%lld over %lld frames, beyond what one encode can hold"),
			WideOutputWidth, WideOutputHeight, OutputFrameCount));
	}
	// Every product of these now fits an int32, which is what the frame buffers are indexed by.
	const int32 LeftWidth = static_cast<int32>(WideLeftWidth);
	const int32 RightWidth = static_cast<int32>(WideRightWidth);
	const int32 OutputWidth = static_cast<int32>(WideOutputWidth);
	const int32 OutputHeight = static_cast<int32>(WideOutputHeight);

	// Default output under Saved/Capture/_compose when the caller didn't specify one.
	FString OutputPath = OutputPathIn;
	if (OutputPath.IsEmpty())
	{
		const FString ComposeTimestamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
		OutputPath = FPaths::ProjectSavedDir() / CaptureRootDirName / TEXT("_compose")
			/ FString::Printf(TEXT("%s_%s.mp4"), *ComposeTimestamp, *Mode);
	}
	OutputPath = FPaths::ConvertRelativePathToFull(OutputPath);
	// The encode always writes an MPEG-4 file; any other extension would name it wrongly.
	if (!FPaths::GetExtension(OutputPath).Equals(TEXT("mp4"), ESearchCase::IgnoreCase))
	{
		return Refuse(FString::Printf(TEXT("OutputPath %s must end in .mp4"), *OutputPath));
	}

	for (int32 InputIndex = 0; InputIndex < FrameSource.Runs.Num(); ++InputIndex)
	{
		const FPlayCheckComposeInputRun& Run = FrameSource.Runs[InputIndex];
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::Compose: %ls input %d = %ls -- %d frames @ %d fps, %dx%d, fills %d output frames",
			*Mode, InputIndex, *Run.RunDirectory, Run.FramePaths.Num(), Run.Fps, Run.Width, Run.Height, Run.OutputFrameCount);
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::Compose: %ls -> %ls at %dx%d @ %d fps, %lld frames",
		*Mode, *OutputPath, OutputWidth, OutputHeight, OutputFps, OutputFrameCount);

	FrameSource.OutputFps = OutputFps;
	FrameSource.ImageWrapperModule = &ImageWrapperModule;
	FrameSource.CachedSourceIndices.Init(INDEX_NONE, FrameSource.Runs.Num());
	FrameSource.CachedPixels.SetNum(FrameSource.Runs.Num());

	TUniqueFunction<bool(int32, TArray<FColor>&, int32&, int32&, FString&)> ProduceFrame =
		[FrameSource = MoveTemp(FrameSource), bSideBySide, LeftWidth, RightWidth, OutputWidth, OutputHeight](
			const int32 OutputFrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError) mutable -> bool
		{
			OutWidth = OutputWidth;
			OutHeight = OutputHeight;
			if (!bSideBySide)
			{
				int32 InputIndex = 0;
				int32 LocalFrameIndex = OutputFrameIndex;
				while (LocalFrameIndex >= FrameSource.Runs[InputIndex].OutputFrameCount)
				{
					LocalFrameIndex -= FrameSource.Runs[InputIndex].OutputFrameCount;
					++InputIndex;
				}
				if (!FrameSource.Fetch(InputIndex, LocalFrameIndex, OutputWidth, OutputHeight, OutError))
				{
					return false;
				}
				OutPixels = FrameSource.CachedPixels[InputIndex];
				return true;
			}

			// Each side's mapping clamps to its last frame, so the shorter clip holds its final frame.
			if (!FrameSource.Fetch(0, OutputFrameIndex, LeftWidth, OutputHeight, OutError)
				|| !FrameSource.Fetch(1, OutputFrameIndex, RightWidth, OutputHeight, OutError))
			{
				return false;
			}
			const TArray<FColor>& LeftPixels = FrameSource.CachedPixels[0];
			const TArray<FColor>& RightPixels = FrameSource.CachedPixels[1];
			OutPixels.SetNumUninitialized(OutputWidth * OutputHeight);
			for (int32 Row = 0; Row < OutputHeight; ++Row)
			{
				FColor* const OutputRow = OutPixels.GetData() + static_cast<int64>(Row) * OutputWidth;
				FMemory::Memcpy(OutputRow, LeftPixels.GetData() + static_cast<int64>(Row) * LeftWidth, LeftWidth * sizeof(FColor));
				FMemory::Memcpy(OutputRow + LeftWidth, RightPixels.GetData() + static_cast<int64>(Row) * RightWidth, RightWidth * sizeof(FColor));
			}
			return true;
		};

	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(OutputPath,
		static_cast<int32>(OutputFrameCount), OutputFps, PlayCheckMp4KeyframeIntervalFrames, MoveTemp(ProduceFrame));

	Out.FrameCount = Outcome.FramesWritten;
	Out.Fps = OutputFps;
	Out.Width = Outcome.EncodedWidth;
	Out.Height = Outcome.EncodedHeight;
	if (!Outcome.bSuccess)
	{
		Out.FailureReason = Outcome.Error;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager::Compose: %ls failed after %d of %lld frames (%.2f s): %ls",
			*Mode, Outcome.FramesWritten, OutputFrameCount, Outcome.Seconds, *Outcome.Error);
		return Out;
	}

	Out.bSuccess = true;
	Out.Status = TEXT("ok");
	Out.OutputPath = OutputPath;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::Compose: ok -- %ls, %d frames at %dx%d @ %d fps in %.2f s, %lld bytes",
		*OutputPath, Out.FrameCount, Out.Width, Out.Height, Out.Fps, Outcome.Seconds, IFileManager::Get().FileSize(*OutputPath));
	return Out;
}

namespace PlayCheckTimecodeFont
{
	// A 5x7 bitmap font covering exactly the glyphs a timecode stamp needs. Deliberately built in
	// rather than drawn with a UFont or a canvas: the stamp has to land in the pixels of a PNG that
	// has already been written to disk, in any project, with no font asset to load and no viewport
	// to draw into. Each glyph is 7 rows of 5 bits, high bit leftmost. It is the fallback where nothing can
	// render the anti-aliased glyph atlas, and the atlas keeps its metrics (GlyphWidth, GlyphHeight).
	struct FGlyph
	{
		TCHAR Character;
		uint8 Rows[GlyphHeight];
	};

	constexpr FGlyph Glyphs[] = {
		{ TEXT('0'), { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } },
		{ TEXT('1'), { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
		{ TEXT('2'), { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } },
		{ TEXT('3'), { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
		{ TEXT('4'), { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
		{ TEXT('5'), { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
		{ TEXT('6'), { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } },
		{ TEXT('7'), { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
		{ TEXT('8'), { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
		{ TEXT('9'), { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
		{ TEXT('.'), { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
		{ TEXT(':'), { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 } },
		{ TEXT('-'), { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
		{ TEXT('+'), { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 } },
		{ TEXT('/'), { 0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10 } },
		{ TEXT('='), { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 } },
		{ TEXT(' '), { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
		{ TEXT('?'), { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 } },
		{ TEXT('A'), { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
		{ TEXT('B'), { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
		{ TEXT('C'), { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
		{ TEXT('D'), { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
		{ TEXT('E'), { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } },
		{ TEXT('F'), { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
		// G H J P Q U V X Y Z were missing until 2026-09-18 and the lookup below returns null
		// SILENTLY, so a burned-in subject name rendered with holes and nothing said so. The
		// stamp text is uppercase by convention, which is exactly the case the table could not
		// cover. Added here purely additively; the reporting half of the fix is in DrawText.
		{ TEXT('G'), { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E } },
		{ TEXT('H'), { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
		{ TEXT('I'), { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
		{ TEXT('J'), { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
		{ TEXT('K'), { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
		{ TEXT('L'), { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
		{ TEXT('M'), { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } },
		{ TEXT('N'), { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 } },
		{ TEXT('O'), { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
		{ TEXT('P'), { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
		{ TEXT('Q'), { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
		{ TEXT('R'), { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
		{ TEXT('S'), { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
		{ TEXT('T'), { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
		{ TEXT('U'), { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
		{ TEXT('V'), { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
		{ TEXT('W'), { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 } },
		{ TEXT('X'), { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
		{ TEXT('Y'), { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } },
		{ TEXT('Z'), { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
	};

	const uint8* FindGlyph(const TCHAR Character)
	{
		const TCHAR Upper = FChar::ToUpper(Character);
		for (const FGlyph& Glyph : Glyphs)
		{
			if (Glyph.Character == Upper)
			{
				return Glyph.Rows;
			}
		}
		return nullptr;
	}

	// The glyph lookup above SKIPS an unknown character, because a hole in one word is better than an
	// aborted stamp, but the skip is not silent: a name rendered with holes and a name rendered
	// correctly would otherwise look identical to every reader and to every log.
	void AccumulateGlyphMisses(FGlyphMissReport& Report, const FString& Unrenderable,
		const FString& SourceText)
	{
		if (Unrenderable.IsEmpty())
		{
			return;
		}
		Report.UnrenderableCharacterCount += Unrenderable.Len();
		for (int32 CharacterIndex = 0; CharacterIndex < Unrenderable.Len(); ++CharacterIndex)
		{
			Report.UnrenderableCharacters.Add(Unrenderable[CharacterIndex]);
		}
		if (Report.FirstOffendingText.IsEmpty())
		{
			Report.FirstOffendingText = SourceText;
		}
	}

	// Folds one frame's report into the pass's. Merged in frame order, so the first offending text is
	// the earliest frame's, as it was when the pass ran one frame at a time.
	void MergeGlyphMisses(FGlyphMissReport& Into, const FGlyphMissReport& From)
	{
		Into.UnrenderableCharacterCount += From.UnrenderableCharacterCount;
		Into.UnrenderableCharacters.Append(From.UnrenderableCharacters);
		if (Into.FirstOffendingText.IsEmpty())
		{
			Into.FirstOffendingText = From.FirstOffendingText;
		}
	}

	void ReportGlyphMisses(const FGlyphMissReport& Report, const TCHAR* const PassName)
	{
		if (Report.UnrenderableCharacterCount <= 0)
		{
			return;
		}
		FString MissingList;
		for (const TCHAR MissingCharacter : Report.UnrenderableCharacters)
		{
			MissingList += FString::Printf(TEXT("'%c'(U+%04X) "), MissingCharacter,
				static_cast<uint32>(MissingCharacter));
		}
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %ls could not render %d character(s) -- missing glyphs %ls-- first seen in '%ls'. The 5x7 stamp font has no row for them and they were skipped, so the burned-in text has holes there.",
			PassName, Report.UnrenderableCharacterCount, *MissingList, *Report.FirstOffendingText);
	}

	// Declared in PlayCheckGlyphAtlas.h. Returns the characters it could NOT draw, in order, so a caller
	// can report them once per pass instead of dropping them without a word.
	FString DrawText(
		TArray<FColor>& Pixels,
		const int32 ImageWidth,
		const int32 ImageHeight,
		const int32 OriginX,
		const int32 OriginY,
		const FString& Text,
		const int32 Scale,
		const FPlayCheckGlyphAtlas* const Atlas)
	{
		const int32 AdvanceX = (GlyphWidth + 1) * Scale;
		const int32 BoxWidth = FMath::Min(ImageWidth - OriginX, Text.Len() * AdvanceX + Scale);
		const int32 BoxHeight = FMath::Min(ImageHeight - OriginY, GlyphHeight * Scale + 2 * Scale);

		for (int32 BoxY = 0; BoxY < BoxHeight; ++BoxY)
		{
			const int32 PixelY = OriginY + BoxY;
			if (PixelY < 0 || PixelY >= ImageHeight)
			{
				continue;
			}
			for (int32 BoxX = 0; BoxX < BoxWidth; ++BoxX)
			{
				const int32 PixelX = OriginX + BoxX;
				if (PixelX < 0 || PixelX >= ImageWidth)
				{
					continue;
				}
				FColor& Pixel = Pixels[PixelY * ImageWidth + PixelX];
				Pixel.R = Pixel.R / 4;
				Pixel.G = Pixel.G / 4;
				Pixel.B = Pixel.B / 4;
			}
		}

		if (Atlas != nullptr)
		{
			// Each character's cell is centred on the 5x7 glyph's slot and its ink kept inside the box: a one-pixel dark
			// halo from the dilated coverage, then white blended by the coverage.
			const FIntPoint CellSize = Atlas->GetCellSize(Scale);
			const int32 FirstPixelX = FMath::Max(0, OriginX);
			const int32 FirstPixelY = FMath::Max(0, OriginY);
			const int32 EndPixelX = FMath::Min(ImageWidth, OriginX + BoxWidth);
			const int32 EndPixelY = FMath::Min(ImageHeight, OriginY + BoxHeight);
			FString UnrenderableCharacters;
			for (int32 CharacterIndex = 0; CharacterIndex < Text.Len(); ++CharacterIndex)
			{
				const uint8* const Coverage = Atlas->FindCoverage(Text[CharacterIndex], Scale);
				if (Coverage == nullptr)
				{
					UnrenderableCharacters.AppendChar(Text[CharacterIndex]);
					continue;
				}
				const uint8* const Halo = Atlas->FindHalo(Text[CharacterIndex], Scale);
				const int32 CellX = OriginX + Scale + CharacterIndex * AdvanceX - Scale / 2;
				for (int32 CellY = 0; CellY < CellSize.Y; ++CellY)
				{
					const int32 PixelY = OriginY + CellY;
					if (PixelY < FirstPixelY || PixelY >= EndPixelY)
					{
						continue;
					}
					for (int32 CellColumn = 0; CellColumn < CellSize.X; ++CellColumn)
					{
						const int32 PixelX = CellX + CellColumn;
						const int32 CellIndex = CellY * CellSize.X + CellColumn;
						if (PixelX < FirstPixelX || PixelX >= EndPixelX || Halo[CellIndex] == 0)
						{
							continue;
						}
						FColor& Pixel = Pixels[PixelY * ImageWidth + PixelX];
						const int32 Shade = 255 - Halo[CellIndex];
						const int32 Ink = Coverage[CellIndex];
						Pixel.R = static_cast<uint8>((Pixel.R * Shade / 255 * (255 - Ink) + 255 * Ink) / 255);
						Pixel.G = static_cast<uint8>((Pixel.G * Shade / 255 * (255 - Ink) + 255 * Ink) / 255);
						Pixel.B = static_cast<uint8>((Pixel.B * Shade / 255 * (255 - Ink) + 255 * Ink) / 255);
					}
				}
			}
			return UnrenderableCharacters;
		}

		FString UnrenderableCharacters;
		int32 PenX = OriginX + Scale;
		const int32 PenY = OriginY + Scale;
		for (int32 CharacterIndex = 0; CharacterIndex < Text.Len(); ++CharacterIndex)
		{
			const uint8* const Rows = FindGlyph(Text[CharacterIndex]);
			if (Rows == nullptr)
			{
				UnrenderableCharacters.AppendChar(Text[CharacterIndex]);
			}
			else
			{
				for (int32 GlyphY = 0; GlyphY < GlyphHeight; ++GlyphY)
				{
					for (int32 GlyphX = 0; GlyphX < GlyphWidth; ++GlyphX)
					{
						const bool bLit = (Rows[GlyphY] & (1 << (GlyphWidth - 1 - GlyphX))) != 0;
						if (!bLit)
						{
							continue;
						}
						for (int32 ScaleY = 0; ScaleY < Scale; ++ScaleY)
						{
							for (int32 ScaleX = 0; ScaleX < Scale; ++ScaleX)
							{
								const int32 PixelX = PenX + GlyphX * Scale + ScaleX;
								const int32 PixelY = PenY + GlyphY * Scale + ScaleY;
								if (PixelX < 0 || PixelX >= ImageWidth
									|| PixelY < 0 || PixelY >= ImageHeight)
								{
									continue;
								}
								Pixels[PixelY * ImageWidth + PixelX] =
									FColor(255, 255, 255, 255);
							}
						}
					}
				}
			}
			PenX += AdvanceX;
		}
		return UnrenderableCharacters;
	}
}

// One frame's decode, draw and re-encode, on a stamp worker. Returns whether the frame was actually
// re-written; every other exit leaves the frame as it was, logged.
static bool StampOneFrame(IImageWrapperModule& ImageWrapperModule, const FPlayCheckFrameStamp& Frame, const int32 Scale,
	const FPlayCheckStampDeck& StampDeck, const FPlayCheckGlyphAtlas* const StampAtlas, PlayCheckTimecodeFont::FGlyphMissReport& OutGlyphMisses)
{
	const FString& FramePath = Frame.FramePath;

	TArray<uint8> CompressedFrame;
	if (!FFileHelper::LoadFileToArray(CompressedFrame, *FramePath))
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager stamp pass: could not read %ls; left unstamped",
			*FramePath);
		return false;
	}

	const TSharedPtr<IImageWrapper> Reader =
		ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
	if (!Reader.IsValid()
		|| !Reader->SetCompressed(CompressedFrame.GetData(), CompressedFrame.Num()))
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager stamp pass: SetCompressed failed for %ls; left unstamped",
			*FramePath);
		return false;
	}

	if (!IsUsablePlayCheckPngSize(Reader->GetWidth(), Reader->GetHeight()))
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager stamp pass: %ls has an unusable size %lldx%lld; left unstamped",
			*FramePath, Reader->GetWidth(), Reader->GetHeight());
		return false;
	}
	const int32 ImageWidth = static_cast<int32>(Reader->GetWidth());
	const int32 ImageHeight = static_cast<int32>(Reader->GetHeight());
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(ImageWidth * ImageHeight);
	if (!Reader->GetRaw(ERGBFormat::BGRA, 8,
			TArrayView64<uint8>(reinterpret_cast<uint8*>(Pixels.GetData()),
								static_cast<int64>(Pixels.Num()) * 4)))
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager stamp pass: GetRaw failed for %ls; left unstamped",
			*FramePath);
		return false;
	}

	// The Deck first, so the text lines stay on top of it.
	if (Frame.DeckImageIndex != INDEX_NONE)
	{
		const FPlayCheckDeckImage& DeckImage = (*StampDeck.Images)[Frame.DeckImageIndex];
		const FVector2f DeckOrigin = UE::PlayCheck::ComputeDeckOrigin(StampDeck.Anchor, StampDeck.Offset, FVector2f(DeckImage.Size),
			FVector2f(static_cast<float>(ImageWidth), static_cast<float>(ImageHeight)));
		UE::PlayCheck::CompositeDeckImage(Pixels, ImageWidth, ImageHeight, DeckImage,
			FIntPoint(FMath::RoundToInt32(DeckOrigin.X), FMath::RoundToInt32(DeckOrigin.Y)));
	}

	const int32 LineAdvance = (PlayCheckTimecodeFont::GlyphHeight * Scale) + (3 * Scale);
	const int32 OriginX = Scale * 2;
	int32 OriginY = Scale * 2;
	for (const FString& Line : Frame.Lines)
	{
		PlayCheckTimecodeFont::AccumulateGlyphMisses(OutGlyphMisses, PlayCheckTimecodeFont::DrawText(
			Pixels, ImageWidth, ImageHeight, OriginX, OriginY, Line, Scale, StampAtlas), Line);
		OriginY += LineAdvance;
	}

	const TSharedPtr<IImageWrapper> Writer =
		ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
	check(Writer.IsValid());
	const bool bSetRawOk = Writer->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor),
		ImageWidth, ImageHeight, ERGBFormat::BGRA, 8);
	ensure(bSetRawOk);
	const TArray64<uint8> StampedPng = Writer->GetCompressed();
	// Written beside the frame and moved over it: the frame is the only copy of its pixels, and writing
	// in place truncates it on open, so a write that fails part way (a full disk) would destroy it.
	const FString StampedPath = FramePath + TEXT(".stamped");
	if (!FFileHelper::SaveArrayToFile(StampedPng, *StampedPath))
	{
		IFileManager::Get().Delete(*StampedPath, false, true, true);
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager stamp pass: could not write %ls; %ls left unstamped",
			*StampedPath, *FramePath);
		return false;
	}
	if (!IFileManager::Get().Move(*FramePath, *StampedPath, true, true, false, /*bDoNotRetryOrError=*/true))
	{
		// Move deletes its destination before moving, so the frame may already be gone; the stamped copy
		// is then the only one left and stays.
		if (IFileManager::Get().FileExists(*FramePath))
		{
			IFileManager::Get().Delete(*StampedPath, false, true, true);
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager stamp pass: could not move %ls over %ls; left unstamped",
				*StampedPath, *FramePath);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Error,
				"FPlayCheckBurstManager stamp pass: could not move %ls over %ls, which is gone -- the stamped frame survives only at %ls",
				*StampedPath, *FramePath, *StampedPath);
		}
		return false;
	}
	return true;
}

void FPlayCheckBurstManager::LaunchStampPass()
{
	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	check(IsInGameThread());
	check(!StampPass.IsValid());
	check(!FilmedClient.CapturedFrameFilenames.IsEmpty());

	// Sorted into the order the composer and the manifest writer walk. The burned-in F index and the
	// delta chain below follow this order, so a frame's stamp, its tile label and its frame_timings[]
	// row agree by construction rather than by zero padding.
	TArray<FString> SortedFilenames = FilmedClient.CapturedFrameFilenames;
	SortCaptureFrameFilenames(SortedFilenames);

	// The burned-in Deck, when every image of it is rendered; a pass without it (an abort before the burn-in finished)
	// draws the text alone.
	FPlayCheckStampDeck StampDeck;
	const FPlayCheckInputBurnInInFlight* const BurnIn = InputBurnIn.IsValid() && InputBurnIn->StampDeck.Images.IsValid() ? InputBurnIn.Get() : nullptr;
	if (BurnIn != nullptr)
	{
		StampDeck = BurnIn->StampDeck;
	}

	// The camera_telemetry off switch, reported once so a reader of the log knows why the frames carry
	// no lens state. The manifest fields are unaffected by it.
	if (ActiveOptions.bTimecode && !ActiveOptions.bCameraTelemetry)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::LaunchStampPass: camera_telemetry is off, so the lens, rotation and subject lines are not drawn -- manifest.json's per-frame camera fields are still written");
	}

	// Every line is formatted here, from the run's own recorded samples, so the workers read nothing the
	// run owns. The deltas are between consecutive frames' recorded clocks.
	TArray<FPlayCheckFrameStamp> Frames;
	Frames.Reserve(SortedFilenames.Num());
	double PreviousWorldElapsedTime = -1.0;
	double PreviousWallClock = -1.0;
	for (int32 FrameIndex = 0; FrameIndex < SortedFilenames.Num(); ++FrameIndex)
	{
		const FString& FrameFilename = SortedFilenames[FrameIndex];
		FPlayCheckFrameStamp& Frame = Frames.AddDefaulted_GetRef();
		Frame.FramePath = FPaths::Combine(FilmedClient.OutputDirectory, FrameFilename);
		if (BurnIn != nullptr)
		{
			if (const int32* const DeckImageIndex = BurnIn->ImageIndexByFilename.Find(FrameFilename))
			{
				Frame.DeckImageIndex = *DeckImageIndex;
			}
		}
		// The text lines are drawn only when the timecode is on; a burn-in alone stamps the Deck.
		if (!ActiveOptions.bTimecode)
		{
			continue;
		}

		// A frame with no recorded clock gets a stamp that says so, rather than no stamp: the
		// absence is itself the finding, and a tile with no numbers on it in a sheet of stamped
		// tiles reads as "this frame came from a path that does not record timing".
		double WorldElapsedTime = -1.0;
		int32 WorldTickCounter = -1;
		if (const TPair<double, int32>* const Timing =
			FilmedClient.CapturedFrameTimingsByFilename.Find(FrameFilename))
		{
			WorldElapsedTime = Timing->Key;
			WorldTickCounter = Timing->Value;
		}
		const double* const WallClock = FilmedClient.CapturedFrameWallClockByFilename.Find(FrameFilename);

		Frame.Lines.Add(FString::Printf(TEXT("F%04d  TICK %d"), FrameIndex, WorldTickCounter));

		FString WorldLine = TEXT("WORLD ?");
		if (WorldElapsedTime >= 0.0)
		{
			WorldLine = FString::Printf(TEXT("WORLD %.4fS"), WorldElapsedTime);
			if (PreviousWorldElapsedTime >= 0.0)
			{
				WorldLine += FString::Printf(TEXT("  D%+.1fMS"),
					(WorldElapsedTime - PreviousWorldElapsedTime) * 1000.0);
			}
			PreviousWorldElapsedTime = WorldElapsedTime;
		}
		Frame.Lines.Add(MoveTemp(WorldLine));

		FString WallLine = TEXT("WALL ?");
		if (WallClock != nullptr)
		{
			WallLine = FString::Printf(TEXT("WALL %.4fS"), *WallClock);
			if (PreviousWallClock >= 0.0)
			{
				WallLine += FString::Printf(TEXT("  D%+.1fMS"),
					(*WallClock - PreviousWallClock) * 1000.0);
			}
			PreviousWallClock = *WallClock;
		}
		Frame.Lines.Add(MoveTemp(WallLine));

		if (!ActiveOptions.bCameraTelemetry)
		{
			continue;
		}

		// The camera lines. Every value comes from the frame's OWN stored sample -- the same absolute
		// reading that became this filename's frame_timings[] entry -- so a frame's stamp and its
		// manifest row cannot disagree. A frame with no sample draws the same "?" sentinel form the
		// clock lines above use rather than omitting the line: an omitted line is indistinguishable
		// from a stamp pass that never ran.
		const FPlayCheckFrameCameraSample* const CameraSample =
			FilmedClient.CapturedFrameCameraByFilename.Find(FrameFilename);
		if (CameraSample == nullptr)
		{
			Frame.Lines.Add(TEXT("LENS ?"));
			Frame.Lines.Add(TEXT("ROT ?  FOV ?"));
			Frame.Lines.Add(TEXT("SUBJ ?"));
			continue;
		}
		Frame.Lines.Add(FString::Printf(TEXT("LENS %.1f %.1f %.1f UU"),
			CameraSample->Location.X, CameraSample->Location.Y, CameraSample->Location.Z));
		Frame.Lines.Add(FString::Printf(TEXT("ROT %.1f %.1f %.1f DEG  FOV %.1f DEG"),
			CameraSample->Rotation.Pitch, CameraSample->Rotation.Yaw,
			CameraSample->Rotation.Roll, CameraSample->FieldOfViewDegrees));
		Frame.Lines.Add(CameraSample->SubjectId.IsEmpty()
			? FString(TEXT("SUBJ NONE"))
			: FString::Printf(TEXT("SUBJ %s  DIST %.1f UU  BEAR %.1f DEG"),
				*CameraSample->SubjectId, CameraSample->SubjectDistanceUu,
				CameraSample->SubjectBearingDegrees));
	}

	const int32 Scale = FMath::Clamp(ActiveOptions.TimecodeScale, 1, 16);
	IImageWrapperModule* const ImageWrapperModule =
		&FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	// Obtained here, on the game thread, and held by the task for as long as its workers draw with it.
	const TSharedPtr<const FPlayCheckGlyphAtlas> StampAtlas = GetStampGlyphAtlas();

	StampPass = MakeUnique<FPlayCheckStampPassInFlight>();
	StampPass->FrameCount = Frames.Num();
	StampPass->bCarriesDeck = BurnIn != nullptr;
	StampWaitTickCount = 0;
	StampPass->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Frames = MoveTemp(Frames), Scale, StampDeck, StampAtlas, ImageWrapperModule]()
		{
			const double StartSeconds = FPlatformTime::Seconds();
			TArray<PlayCheckTimecodeFont::FGlyphMissReport> FrameGlyphMisses;
			FrameGlyphMisses.SetNum(Frames.Num());
			TArray<bool> bFrameStamped;
			bFrameStamped.Init(false, Frames.Num());
			const int32 MinFramesPerBatch = FMath::Max(1, FMath::DivideAndRoundUp(Frames.Num(), MaxStampPassWorkers));
			ParallelFor(TEXT("PlayCheckStampPass"), Frames.Num(), MinFramesPerBatch,
				[&Frames, &FrameGlyphMisses, &bFrameStamped, &StampDeck, &StampAtlas, Scale, ImageWrapperModule](const int32 FrameIndex)
				{
					bFrameStamped[FrameIndex] = StampOneFrame(*ImageWrapperModule, Frames[FrameIndex], Scale, StampDeck, StampAtlas.Get(),
						FrameGlyphMisses[FrameIndex]);
				},
				EParallelForFlags::BackgroundPriority);

			FPlayCheckStampPassOutcome Outcome;
			for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
			{
				Outcome.StampedCount += bFrameStamped[FrameIndex] ? 1 : 0;
				PlayCheckTimecodeFont::MergeGlyphMisses(Outcome.GlyphMisses, FrameGlyphMisses[FrameIndex]);
			}
			Outcome.Seconds = FPlatformTime::Seconds() - StartSeconds;
			return Outcome;
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);

	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::LaunchStampPass: stamping %d frames on up to %d workers at scale %d (timecode=%d, camera_telemetry=%d, input burn-in %ls, token %llu)",
		StampPass->FrameCount, MaxStampPassWorkers, Scale, ActiveOptions.bTimecode ? 1 : 0, ActiveOptions.bCameraTelemetry ? 1 : 0,
		BurnIn != nullptr ? *FString::Printf(TEXT("of %d image(s)"), StampDeck.Images->Num()) : TEXT("none"), ActiveRunToken);
}

void FPlayCheckBurstManager::CollectStampPass()
{
	check(IsInGameThread());
	check(StampPass.IsValid() && StampPass->Task.IsCompleted());
	const FPlayCheckStampPassOutcome& Outcome = StampPass->Task.GetResult();
	StampedCount = Outcome.StampedCount;
	if (StampPass->bCarriesDeck)
	{
		// A frame that failed to stamp was left as it was saved, without the Deck.
		const bool bEveryFrameStamped = Outcome.StampedCount == StampPass->FrameCount;
		PipelineClient().InputBurnInStatus = bEveryFrameStamped ? TEXT("ok") : TEXT("partial");
		UE_CLOGF(!bEveryFrameStamped, LogPlayCheck, Warning, "FPlayCheckBurstManager::CollectStampPass: the input display was burned into %d of %d frames; the rest failed to stamp (token %llu)",
			Outcome.StampedCount, StampPass->FrameCount, ActiveRunToken);
	}
	PlayCheckTimecodeFont::ReportGlyphMisses(Outcome.GlyphMisses, TEXT("the full-frame stamp pass"));
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::CollectStampPass: stamped %d of %d frames in %.1f s on worker tasks, while %d game ticks went by (token %llu)",
		StampedCount, StampPass->FrameCount, Outcome.Seconds, StampWaitTickCount, ActiveRunToken);
	StampPass.Reset();
	bStampPassDone = true;
}

bool FPlayCheckBurstManager::AdvanceInputBurnIn()
{
	check(IsInGameThread());
	check(!bBackfillRun);
	FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	const int32 PlayerNumber = FilmedClient.Player.Number;
	if (!bInputBurnInDecided)
	{
		bInputBurnInDecided = true;
		if (!ActiveOptions.bInputBurnIn)
		{
			FilmedClient.InputBurnInStatus = TEXT("skipped:off");
			UE_LOGF(LogPlayCheck, Log, "input burn-in for player %d: skipped -- input_burn_in is off (token %llu)", PlayerNumber, ActiveRunToken);
			return true;
		}
		if (ActiveOptions.bRealtime)
		{
			// The stills and the mp4 already hold the live display: the recorder composites its Deck into the render
			// target it films, or with show-UI films the backbuffer the overlay is drawn into.
			FilmedClient.InputBurnInStatus = TEXT("skipped:realtime");
			UE_LOGF(LogPlayCheck, Log, "input burn-in for player %d: skipped -- a Realtime capture records the live input display instead (token %llu)",
				PlayerNumber, ActiveRunToken);
			return true;
		}
		if (FilmedClient.bRecorderRows)
		{
			// The Deck is burned into frame PNGs after the run, and this run's mp4 was encoded as its frames were drawn.
			FilmedClient.InputBurnInStatus = TEXT("skipped:gpu_recorder");
			UE_LOGF(LogPlayCheck, Log, "input burn-in for player %d: skipped -- the run's mp4 was encoded as its frames were drawn, so neither it nor its stills carry one (token %llu)",
				PlayerNumber, ActiveRunToken);
			return true;
		}

		TArray<FString> SortedFilenames = FilmedClient.CapturedFrameFilenames;
		SortCaptureFrameFilenames(SortedFilenames);
		TArray<int64> SavedEngineFrames;
		SavedEngineFrames.Reserve(SortedFilenames.Num());
		for (const FString& Filename : SortedFilenames)
		{
			const FPlayCheckFrameEngineClock* const EngineClock = FilmedClient.CapturedFrameEngineClockByFilename.Find(Filename);
			SavedEngineFrames.Add(EngineClock != nullptr && EngineClock->EngineFrame >= 0 ? EngineClock->EngineFrame : INDEX_NONE);
		}
		const int32 AfterEffectFrames = UE::PlayCheck::GetInputAfterEffectFrames();
		const FPlayCheckPlayerInputRecord& Record = FilmedClient.InputRecord;
		const FPlayCheckInputFrames Frames = UE::PlayCheck::DeriveInputFrames(Record, SavedEngineFrames, AfterEffectFrames);
		if (Frames.UsedInputs.IsEmpty())
		{
			// A filmed client nobody drove in the saved range gets no Deck.
			FilmedClient.InputBurnInStatus = TEXT("skipped:no_input");
			UE_LOGF(LogPlayCheck, Log, "input burn-in for player %d: skipped -- none of its %d recorded input(s) was used over its %d saved frame(s) (token %llu)",
				PlayerNumber, static_cast<int32>(Algo::CountIf(Record.Inputs, [](const FPlayCheckRecordedInputDesc& Input) { return !UE::PlayCheck::IsKeyReach(Input); })),
				SortedFilenames.Num(), ActiveRunToken);
			return true;
		}

		// One layout for the whole capture, built from the inputs it used only, against the size its frames were read at.
		const FPlayCheckDeckSettings Settings = FPlayCheckDeckSettings::FromConsoleVariables();
		const FPlayCheckBurnedDeck Deck = UE::PlayCheck::MakeBurnedDeck(Record, Frames.UsedInputs, Settings.LabelStyle);
		ensureMsgf(!Deck.Controls.IsEmpty(), TEXT("input burn-in for player %d: %d used input(s) gave no control to burn in"), PlayerNumber, Frames.UsedInputs.Num());
		const FPlayCheckDeckLayout Layout = UE::PlayCheck::BuildDeckLayout(Deck.Controls, FVector2f(FilmedClient.FrameSize), Settings);
		TUniquePtr<FPlayCheckDeckRenderer> Renderer = FPlayCheckDeckRenderer::Create(Layout, Deck.Controls, Settings);
		if (!Renderer.IsValid())
		{
			FilmedClient.InputBurnInStatus = TEXT("skipped:no_renderer");
			if (!bInputBurnInNoRendererLogged)
			{
				bInputBurnInNoRendererLogged = true;
				UE_LOGF(LogPlayCheck, Warning, "input burn-in for player %d: skipped -- nothing can render in this process, so no saved frame of this run carries the input display (token %llu)",
					PlayerNumber, ActiveRunToken);
			}
			return true;
		}

		InputBurnIn = MakeUnique<FPlayCheckInputBurnInInFlight>();
		InputBurnIn->StartSeconds = FPlatformTime::Seconds();
		InputBurnIn->Renderer = MoveTemp(Renderer);
		InputBurnIn->StampDeck.Anchor = Settings.Anchor;
		InputBurnIn->StampDeck.Offset = Settings.Offset;
		// What PlayCheck sent, as the manifest counts it: the game's readings of the actions a key reaches are left out.
		InputBurnIn->RecordedInputCount = static_cast<int32>(Algo::CountIf(Record.Inputs,
			[](const FPlayCheckRecordedInputDesc& Input) { return !UE::PlayCheck::IsKeyReach(Input); }));
		InputBurnIn->FrameCount = SortedFilenames.Num();
		for (const int32 InputIndex : Frames.UsedInputs)
		{
			if (!UE::PlayCheck::IsKeyReach(Record.Inputs[InputIndex]))
			{
				InputBurnIn->UsedInputNames.Add(Record.Inputs[InputIndex].Name);
			}
		}
		for (int32 FrameIndex = 0; FrameIndex < SortedFilenames.Num(); ++FrameIndex)
		{
			const FPlayCheckInputFrameState& Frame = Frames.Frames[FrameIndex];
			if (Frame.EngineFrame == INDEX_NONE)
			{
				continue;
			}
			FPlayCheckDeckViewState ViewState = UE::PlayCheck::MakeBurnedViewState(Deck, Frame, AfterEffectFrames);
			TArray<int32>& Bucket = InputBurnIn->DistinctStatesByHash.FindOrAdd(UE::PlayCheck::HashDeckViewState(ViewState));
			const int32* const Existing = Bucket.FindByPredicate([this, &ViewState](const int32 StateIndex)
			{
				return UE::PlayCheck::IsSameDeckViewState(InputBurnIn->DistinctStates[StateIndex], ViewState);
			});
			const int32 StateIndex = Existing != nullptr ? *Existing : InputBurnIn->DistinctStates.Add(MoveTemp(ViewState));
			if (Existing == nullptr)
			{
				Bucket.Add(StateIndex);
			}
			InputBurnIn->ImageIndexByFilename.Add(SortedFilenames[FrameIndex], StateIndex);
		}
		for (int32 ControlIndex = 0; ControlIndex < Deck.Controls.Num(); ++ControlIndex)
		{
			TArray<FString> Captions;
			for (const FPlayCheckDeckViewState& DistinctState : InputBurnIn->DistinctStates)
			{
				const FString& KeyCaption = DistinctState.Controls[ControlIndex].KeyCaption;
				if (!KeyCaption.IsEmpty())
				{
					Captions.AddUnique(KeyCaption);
				}
			}
			const FString& Label = Deck.Controls[ControlIndex].Label;
			InputBurnIn->BurnedControls.Add(Captions.IsEmpty() ? Label : FString::Printf(TEXT("%s [%s]"), *Label, *FString::Join(Captions, TEXT("/"))));
		}
		UE_LOGF(LogPlayCheck, Log, "input burn-in for player %d: rendering %d distinct state(s) of a %dx%d Deck, %d per tick (token %llu)",
			PlayerNumber, InputBurnIn->DistinctStates.Num(), InputBurnIn->Renderer->GetSize().X, InputBurnIn->Renderer->GetSize().Y,
			UE::PlayCheck::GetBurnInRendersPerTick(), ActiveRunToken);
	}

	if (!InputBurnIn.IsValid() || InputBurnIn->StampDeck.Images.IsValid())
	{
		return true;
	}
	const int32 RendersThisTick = UE::PlayCheck::GetBurnInRendersPerTick();
	for (int32 RenderIndex = 0; RenderIndex < RendersThisTick && InputBurnIn->Images.Num() < InputBurnIn->DistinctStates.Num(); ++RenderIndex)
	{
		InputBurnIn->Images.Add(InputBurnIn->Renderer->Render(InputBurnIn->DistinctStates[InputBurnIn->Images.Num()]));
	}
	if (InputBurnIn->Images.Num() < InputBurnIn->DistinctStates.Num())
	{
		return false;
	}
	InputBurnIn->StampDeck.Images = MakeShared<TArray<FPlayCheckDeckImage>>(MoveTemp(InputBurnIn->Images));
	InputBurnIn->Renderer.Reset();
	UE_LOGF(LogPlayCheck, Log, "input burn-in for player %d: %d used of %d recorded inputs (%ls) as %d control(s) (%ls), %d distinct states over %d frames in %.1f s (token %llu)",
		PlayerNumber, InputBurnIn->UsedInputNames.Num(), InputBurnIn->RecordedInputCount, *FString::Join(InputBurnIn->UsedInputNames, TEXT(", ")),
		InputBurnIn->BurnedControls.Num(), *FString::Join(InputBurnIn->BurnedControls, TEXT(", ")), InputBurnIn->StampDeck.Images->Num(), InputBurnIn->FrameCount, FPlatformTime::Seconds() - InputBurnIn->StartSeconds, ActiveRunToken);
	return true;
}

void FPlayCheckBurstManager::LaunchSheetCompose()
{
	check(IsInGameThread());
	check(!SheetCompose.IsValid());
	check(!Mp4StillsWrite.IsValid());
	IImageWrapperModule* const ImageWrapperModule =
		&FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	SheetGlyphAtlas = GetStampGlyphAtlas();
	SheetCompose = MakeUnique<FPlayCheckSheetComposeInFlight>();
	SheetCompose->StartSeconds = FPlatformTime::Seconds();
	SheetCompose->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[this, ImageWrapperModule]()
		{
			// A recorder run's frames are in its mp4 alone: opened, read and closed on this thread.
			TUniquePtr<IPlayCheckFrameSource> Mp4Frames;
			const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
			if (FilmedClient.bRecorderRows && FilmedClient.DeliveredFrameCount > 0)
			{
				FString JoinNote;
				FString OpenError;
				Mp4Frames = OpenPlayCheckMp4FrameSource(FilmedClient.RealtimeMp4Path, TArray<TSharedPtr<FJsonObject>>(), FilmedClient.CaptureFrameSize, JoinNote, OpenError);
				if (!Mp4Frames.IsValid())
				{
					UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager: the sheets of player %d could not be composed from its mp4 -- %ls",
						FilmedClient.Player.Number, *OpenError);
					return false;
				}
			}
			const bool bComposed = ComposeContactSheetsNative(*ImageWrapperModule, Mp4Frames.Get());
			// The grid's tiles come from the same clean frames, before the stamp pass rewrites them.
			if (!FilmedClient.GridTileFilenames.IsEmpty())
			{
				CutCrossClientGridTiles(*ImageWrapperModule, Mp4Frames.Get());
			}
			return bComposed;
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::LaunchSheetCompose: composing contact sheets from %d frames on a worker task (token %llu)",
		PipelineClient().DeliveredFrameCount, ActiveRunToken);
}

bool FPlayCheckBurstManager::CollectSheetCompose()
{
	check(IsInGameThread());
	check(SheetCompose.IsValid() && SheetCompose->Task.IsCompleted());
	const bool bOk = SheetCompose->Task.GetResult();
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::CollectSheetCompose: ok=%d %.1f ms after launch (%d sheets, token %llu)",
		bOk ? 1 : 0, (FPlatformTime::Seconds() - SheetCompose->StartSeconds) * 1000.0, ComposedSheetFilenames.Num(), ActiveRunToken);
	SheetCompose.Reset();
	return bOk;
}

void FPlayCheckBurstManager::ResetComposedSheets()
{
	ComposedSheetFilenames.Reset();
	ComposedSheetFrameFirsts.Reset();
	ComposedSheetFrameLasts.Reset();
	ComposedSheetTileCounts.Reset();
	ComposedOverviewSheetFilename.Reset();
	ComposedOverviewStride = 0;
	ComposedOverviewFrameIndices.Reset();
	ComposedOverviewTileWidth = 0;
	ComposedOverviewTileHeight = 0;
	ComposedOverviewGridCols = 0;
	ComposedOverviewGridRows = 0;
}

bool FPlayCheckBurstManager::ComposeContactSheetsNative(IImageWrapperModule& ImageWrapperModule, IPlayCheckFrameSource* const Mp4Frames)
{
	FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	const int32 Cols = FMath::Max(1, ActiveOptions.SheetGridCols);
	const int32 Rows = FMath::Max(1, ActiveOptions.SheetGridRows);
	const int32 TileBoxWidth = FMath::Max(1, ActiveOptions.TileWidth);
	const int32 TileBoxHeight = FMath::Max(1, ActiveOptions.TileHeight);
	const int32 TilesPerSheet = Cols * Rows;

	if (FilmedClient.DeliveredFrameCount <= 0)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: no frames delivered; skipping sheet composition");
		return true;
	}

	const int32 SheetCount = FMath::DivideAndRoundUp(FilmedClient.DeliveredFrameCount, TilesPerSheet);

	ResetComposedSheets();
	// Cleared here and not only at the reset sites, because this function is the ONLY writer of
	// this map and it runs again on a backfill over the same filenames: a stale entry from the
	// live run would otherwise be republished beside sheets that were composed from scratch.
	FilmedClient.CapturedFrameMotionByFilename.Reset();

	// A tile line fits about this many characters: the tile stamp scale below is TileWidth/140,
	// so a 280px tile draws at scale 2 and a 5x7 glyph plus its spacing is 12 pixels wide. The
	// budget is checked rather than assumed, because a line that overruns it does not look
	// broken -- it just loses its tail off the edge of the tile, in the sheet, silently.
	const int32 TileCameraLineMaxCharacters = 23;
	PlayCheckTimecodeFont::FGlyphMissReport TileGlyphMisses;
	bool bTileCameraLineLogged = false;
	bool bTileCameraLineOverrunLogged = false;

	// Sort frames same way the legacy manifest writer did, so contact-sheet tile order
	// matches frame_NNNN order.
	TArray<FString> SortedFilenames = FilmedClient.CapturedFrameFilenames;
	SortCaptureFrameFilenames(SortedFilenames);

	// tile_width/tile_height are a BOUNDING BOX, not the tile shape: the source is fitted inside them
	// with its aspect preserved. Stretching to the box silently lies about the footage -- a portrait
	// 1292x1802 capture squeezed into the 480x270 default came out looking short and wide, which is
	// exactly the kind of thing a contact sheet exists to let you judge. Every frame in a run shares
	// dimensions, so measuring the first is enough and the grid stays uniform.
	int32 TileWidth = TileBoxWidth;
	int32 TileHeight = TileBoxHeight;
	// Hoisted out of the probe block below because the overview pass at the tail of this function
	// needs the same measurement to fit its own tile, and Probe is scoped to that block. They stay
	// 0 on the "could not measure" branch, which is what the overview pass skips on: an overview
	// stretched to a guessed box is worse than no overview.
	int32 SourceFrameWidth = 0;
	int32 SourceFrameHeight = 0;
	if (Mp4Frames != nullptr)
	{
		SourceFrameWidth = Mp4Frames->GetFrameSize().X;
		SourceFrameHeight = Mp4Frames->GetFrameSize().Y;
		const double FitScale = FMath::Min(static_cast<double>(TileBoxWidth) / SourceFrameWidth, static_cast<double>(TileBoxHeight) / SourceFrameHeight);
		TileWidth = FMath::Max(1, FMath::RoundToInt(SourceFrameWidth * FitScale));
		TileHeight = FMath::Max(1, FMath::RoundToInt(SourceFrameHeight * FitScale));
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: source %dx%d (frames of %ls) fitted to %dx%d tiles (box %dx%d)",
			SourceFrameWidth, SourceFrameHeight, *FilmedClient.RealtimeMp4Path, TileWidth, TileHeight, TileBoxWidth, TileBoxHeight);
	}
	else
	{
		TArray<uint8> FirstFrameData;
		const FString FirstFramePath = FilmedClient.OutputDirectory / SortedFilenames[0];
		const TSharedPtr<IImageWrapper> Probe = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		check(Probe.IsValid());
		if (FFileHelper::LoadFileToArray(FirstFrameData, *FirstFramePath)
			&& Probe->SetCompressed(FirstFrameData.GetData(), FirstFrameData.Num())
			&& Probe->GetWidth() > 0 && Probe->GetHeight() > 0)
		{
			const double FitScale = FMath::Min(
				static_cast<double>(TileBoxWidth) / Probe->GetWidth(),
				static_cast<double>(TileBoxHeight) / Probe->GetHeight());
			TileWidth = FMath::Max(1, FMath::RoundToInt(Probe->GetWidth() * FitScale));
			TileHeight = FMath::Max(1, FMath::RoundToInt(Probe->GetHeight() * FitScale));
			SourceFrameWidth = Probe->GetWidth();
			SourceFrameHeight = Probe->GetHeight();
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager::ComposeContactSheetsNative: source %dx%d fitted to %dx%d tiles (box %dx%d)",
				SourceFrameWidth, SourceFrameHeight, TileWidth, TileHeight, TileBoxWidth, TileBoxHeight);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager::ComposeContactSheetsNative: could not measure %ls; tiles may be stretched",
				*FirstFramePath);
		}
	}

	const int32 SheetWidth = Cols * TileWidth;

	// The previous frame's fitted tile, carried so each frame can be differenced against the one
	// before it. Hoisted above the SHEET loop and not the tile loop: GlobalFrameIndex runs
	// monotonically across the whole nested loop, so a buffer scoped one level lower would forget
	// its predecessor at every sheet boundary and insert a discontinuity every TilesPerSheet
	// frames that is an artifact of the grid rather than of the footage. TileWidth/TileHeight are
	// measured once above and constant for the run, so one buffer of a fixed size serves the pass.
	TArray<FColor> PreviousTilePixels;
	bool bHasPreviousTilePixels = false;

	for (int32 SheetIndex = 0; SheetIndex < SheetCount; ++SheetIndex)
	{
		const int32 FrameFirst = SheetIndex * TilesPerSheet;
		const int32 FrameLast = FMath::Min((SheetIndex + 1) * TilesPerSheet - 1, FilmedClient.DeliveredFrameCount - 1);
		const int32 TilesThisSheet = FrameLast - FrameFirst + 1;

		// Height follows the rows actually used, not the configured grid: a 4x3 grid holding 8 frames
		// needs 2 rows, and reserving the third only added a band of dead black to every short sheet
		// (the common case -- the last sheet of any run is usually partial). Any remainder inside the
		// final row is still zero-filled.
		const int32 RowsThisSheet = FMath::Min(Rows, FMath::DivideAndRoundUp(TilesThisSheet, Cols));
		const int32 SheetHeight = RowsThisSheet * TileHeight;

		// Opaque black, not SetNumZeroed: zeroed pixels are TRANSPARENT black, so an unused slot in a
		// partial row rendered white or black depending on what the viewer composited it against. A
		// diagnostic image should look the same everywhere. FPlayCheckCaptureOptions::ToBurstOptions
		// refuses a grid and tile box whose sheet would exceed the int32 index, and a fitted tile never
		// exceeds its box, so the assert below holds for every validated option set.
		TArray<FColor> SheetPixels;
		const int64 SheetPixelCount = static_cast<int64>(SheetWidth) * static_cast<int64>(SheetHeight);
		checkf(SheetPixelCount > 0 && SheetPixelCount <= MAX_int32,
			TEXT("FPlayCheckBurstManager: dense sheet %dx%d (tile %dx%d, grid %dx%d) is %lld pixels -- beyond what one TArray<FColor> can index; lower tile_width/tile_height or sheet_cols/sheet_rows"),
			SheetWidth, SheetHeight, TileWidth, TileHeight, Cols, RowsThisSheet, SheetPixelCount);
		SheetPixels.Init(FColor::Black, static_cast<int32>(SheetPixelCount));

		for (int32 TileIndexInSheet = 0; TileIndexInSheet < TilesThisSheet; ++TileIndexInSheet)
		{
			const int32 GlobalFrameIndex = FrameFirst + TileIndexInSheet;
			TArray<FColor> SrcPixels;
			int32 SrcWidth = 0;
			int32 SrcHeight = 0;
			FString LoadError;
			if (!LoadPlayCheckComposeFrame(ImageWrapperModule, Mp4Frames, FilmedClient, SortedFilenames[GlobalFrameIndex], SrcPixels, SrcWidth, SrcHeight, LoadError))
			{
				UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::ComposeContactSheetsNative: %ls", *LoadError);
				return false;
			}

			// Resize via FImageCore::ResizeImage (preferred over FImageUtils per ImageUtils.cpp comment).
			TArray<FColor> TilePixels;
			TilePixels.SetNumUninitialized(TileWidth * TileHeight);
			const FImageView SrcView(SrcPixels.GetData(), SrcWidth, SrcHeight, EGammaSpace::sRGB);
			const FImageView DstView(TilePixels.GetData(), TileWidth, TileHeight, EGammaSpace::sRGB);
			FImageCore::ResizeImage(SrcView, DstView);

			// The per-frame difference, taken HERE: after the resize and BEFORE the tile restamp
			// below. The restamp draws into TilePixels in place and every line it draws changes
			// every frame -- at this tile size the stamp scale is 2 and two lines of up to 23
			// characters occupy on the order of a fifth of the tile -- so a difference taken after
			// it would largely measure our own overlay and would read as change on a completely
			// static shot. An index that is confidently wrong in the direction a reader trusts is
			// worse than no index.
			//
			// It lives in the composer and not in the cheaper full-resolution stamp pass, which
			// already holds a decoded and not-yet-drawn-on buffer, because that pass is gated on
			// bTimecode and is skipped unconditionally on every backfill: a timecode=0 run or a
			// re-compose would then publish an empty index column beside sheets that exist. This
			// function runs on every path. Recorded here so the choice is not re-litigated.
			//
			// Cost is one subtract-and-accumulate per channel over a buffer already in cache,
			// against the multi-megapixel decode and resize this loop just performed for the same
			// frame. There is deliberately no second decode and no second resize.
			if (bHasPreviousTilePixels && PreviousTilePixels.Num() == TilePixels.Num())
			{
				uint64 AbsoluteChannelDifferenceSum = 0;
				for (int32 PixelIndex = 0; PixelIndex < TilePixels.Num(); ++PixelIndex)
				{
					const FColor& CurrentPixel = TilePixels[PixelIndex];
					const FColor& PreviousPixel = PreviousTilePixels[PixelIndex];
					// Blue, green and red only. These tiles are opaque, so alpha contributes a
					// constant zero that would dilute the mean by a quarter and say nothing.
					AbsoluteChannelDifferenceSum += static_cast<uint64>(
						FMath::Abs(static_cast<int32>(CurrentPixel.B) - static_cast<int32>(PreviousPixel.B))
						+ FMath::Abs(static_cast<int32>(CurrentPixel.G) - static_cast<int32>(PreviousPixel.G))
						+ FMath::Abs(static_cast<int32>(CurrentPixel.R) - static_cast<int32>(PreviousPixel.R)));
				}
				const double FrameDifferenceMeanAbs =
					static_cast<double>(AbsoluteChannelDifferenceSum)
					/ (static_cast<double>(TilePixels.Num()) * 3.0);
				FilmedClient.CapturedFrameMotionByFilename.Add(
					SortedFilenames[GlobalFrameIndex], FrameDifferenceMeanAbs);
			}

			// Carried unconditionally, so the chain continues across a sheet boundary. The very
			// first frame of the run writes no entry at all and the manifest writer turns that
			// into JSON null -- it has no predecessor and never will.
			PreviousTilePixels = TilePixels;
			bHasPreviousTilePixels = true;

			// Re-stamp the TILE at tile resolution. The frame already carries a
			// timecode, but a sheet tile is roughly a ninth of a frame's width
			// (a 2526px frame becomes a ~280px tile), so the frame's stamp
			// survives the downscale as an illegible smear -- confirmed by the
			// developer reading both: "not readable in the contact sheets, but
			// totally fine in the single frame pictures". A sheet is the primary
			// diagnostic, so it has to carry its own legible stamp rather than a
			// shrunken copy of someone else's. Two lines only: the frame index and
			// the world delta, which is what a sheet is read for.
			if (ActiveOptions.bTimecode)
			{
				const FString& TileFilename = SortedFilenames[GlobalFrameIndex];
				double TileWorldElapsedTime = -1.0;
				if (const TPair<double, int32>* const TileTiming =
					FilmedClient.CapturedFrameTimingsByFilename.Find(TileFilename))
				{
					TileWorldElapsedTime = TileTiming->Key;
				}

				FString TileStamp = FString::Printf(TEXT("F%04d"), GlobalFrameIndex);
				if (TileWorldElapsedTime >= 0.0)
				{
					TileStamp += FString::Printf(TEXT(" %.3fS"), TileWorldElapsedTime);
				}

				// Scale the stamp to the tile, not to the frame: a fixed scale that
				// is right for one tile size is wrong for every other.
				const int32 TileStampScale = FMath::Clamp(TileWidth / 140, 1, 4);
				const int32 TileLineAdvance =
					(PlayCheckTimecodeFont::GlyphHeight * TileStampScale) + (3 * TileStampScale);
				AccumulateGlyphMisses(TileGlyphMisses, PlayCheckTimecodeFont::DrawText(
					TilePixels, TileWidth, TileHeight, TileStampScale, TileStampScale,
					TileStamp, TileStampScale, SheetGlyphAtlas.Get()), TileStamp);

				// EXACTLY ONE camera line on a tile, and which two quantities get it is a design
				// call: distance and field of view are the pair that answers "is this the shot I
				// asked for" at a glance. A tile line fits about TileCameraLineMaxCharacters
				// characters, because TileStampScale is derived from the tile width -- anything
				// longer renders off the tile edge, in the sheet, which is where it is needed
				// most.
				if (ActiveOptions.bCameraTelemetry)
				{
					const FPlayCheckFrameCameraSample* const TileCameraSample =
						FilmedClient.CapturedFrameCameraByFilename.Find(TileFilename);
					// No staged subject reads as SUBJ NONE, as the frame stamp and the manifest have it,
					// never as its -1 distance sentinel. A subject past 10 km reads in kilometres, so a
					// far one still fits the line; the manifest keeps the exact distance.
					const double SubjectDistanceUu = TileCameraSample != nullptr ? TileCameraSample->SubjectDistanceUu : 0.0;
					const FString TileDistance = SubjectDistanceUu < 1.0e6
						? FString::Printf(TEXT("%.0fUU"), SubjectDistanceUu)
						: FString::Printf(TEXT("%.0fKM"), SubjectDistanceUu / 1.0e5);
					const FString TileCameraLine = TileCameraSample == nullptr
						? FString(TEXT("DIST ? FOV ?"))
						: TileCameraSample->SubjectId.IsEmpty()
							? FString::Printf(TEXT("SUBJ NONE FOV %.0f"), TileCameraSample->FieldOfViewDegrees)
							: FString::Printf(TEXT("DIST %s FOV %.0f"), *TileDistance, TileCameraSample->FieldOfViewDegrees);
					// Data, not an invariant: a subject absurdly far or an unusual FOV can still overrun.
					if (TileCameraLine.Len() > TileCameraLineMaxCharacters && !bTileCameraLineOverrunLogged)
					{
						bTileCameraLineOverrunLogged = true;
						UE_LOGF(LogPlayCheck, Warning,
							"FPlayCheckBurstManager::ComposeContactSheetsNative: the tile camera line '%ls' is %d characters and the budget at a %dpx tile is %d -- the tail of it renders off the tile edge (said once per compose)",
							*TileCameraLine, TileCameraLine.Len(), TileWidth,
							TileCameraLineMaxCharacters);
					}
					if (!bTileCameraLineLogged)
					{
						bTileCameraLineLogged = true;
						UE_LOGF(LogPlayCheck, Log,
							"FPlayCheckBurstManager::ComposeContactSheetsNative: tile camera line '%ls' (%d characters, budget %d, tile %dpx, scale %d)",
							*TileCameraLine, TileCameraLine.Len(), TileCameraLineMaxCharacters,
							TileWidth, TileStampScale);
					}
					AccumulateGlyphMisses(TileGlyphMisses, PlayCheckTimecodeFont::DrawText(
						TilePixels, TileWidth, TileHeight, TileStampScale,
						TileStampScale + TileLineAdvance, TileCameraLine, TileStampScale, SheetGlyphAtlas.Get()),
						TileCameraLine);
				}
			}

			// Blit into SheetPixels at (Col*TileWidth, Row*TileHeight).
			const int32 Col = TileIndexInSheet % Cols;
			const int32 Row = TileIndexInSheet / Cols;
			const int32 DstOriginX = Col * TileWidth;
			const int32 DstOriginY = Row * TileHeight;
			for (int32 RowIndex = 0; RowIndex < TileHeight; ++RowIndex)
			{
				const int32 DstOffset = (DstOriginY + RowIndex) * SheetWidth + DstOriginX;
				const int32 SrcOffset = RowIndex * TileWidth;
				FMemory::Memcpy(
					&SheetPixels[DstOffset],
					&TilePixels[SrcOffset],
					static_cast<SIZE_T>(TileWidth) * sizeof(FColor));
			}
		}

		// Encode sheet PNG (inverse of decode).
		const FString SheetFilename = FString::Printf(TEXT("contact_sheet_%02d.png"), SheetIndex + 1);
		const FString SheetPath = FilmedClient.OutputDirectory / SheetFilename;
		const TSharedPtr<IImageWrapper> Writer =
			ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		check(Writer.IsValid());
		const bool bSetOk = Writer->SetRaw(
			SheetPixels.GetData(),
			static_cast<int64>(SheetPixels.Num()) * 4,
			SheetWidth, SheetHeight, ERGBFormat::BGRA, 8);
		ensure(bSetOk);
		const TArray64<uint8>& Compressed = Writer->GetCompressed(/*Quality=*/ 0);
		if (!FFileHelper::SaveArrayToFile(Compressed, *SheetPath))
		{
			UE_LOGF(LogPlayCheck, Error,
				"FPlayCheckBurstManager::ComposeContactSheetsNative: SaveArrayToFile failed %ls", *SheetPath);
			return false;
		}

		ComposedSheetFilenames.Add(SheetFilename);
		ComposedSheetFrameFirsts.Add(FrameFirst);
		ComposedSheetFrameLasts.Add(FrameLast);
		ComposedSheetTileCounts.Add(TilesThisSheet);

		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: wrote %ls (frames %d..%d, %d tiles, %dx%d)",
			*SheetPath, FrameFirst, FrameLast, TilesThisSheet, SheetWidth, SheetHeight);
	}

	// ------------------------------------------------------------------ the overview sheet
	// ONE strided sheet spanning the WHOLE run: the root node a reader descends from, so review
	// cost stops scaling with shot length. It is composed here, after the dense sheets, and it is
	// published into its OWN members -- it is never appended to the three dense arrays and never
	// named like a dense sheet. Both of those are load-bearing rather than tidy: a reader may pool
	// the successive-tile differences of every contact_sheets[] entry into one mean (a strided
	// sheet's tiles are SECONDS apart and would inflate it) and re-derive each listed sheet's tile
	// size from the run's sheet_grid (an overview at its own tile height is not a whole number of
	// those tiles, so that reader fails), and another may select sheets by globbing the dense
	// filename.
	//
	// The option bounds budget the overview for sources up to MaxCheckedOverviewSourceAspect:1, since
	// its tile width follows the frame's aspect and no option parser can know that aspect. This
	// bound is measured on the real frame, so an unusually wide source is refused by name here
	// instead of reaching the pixel-count assert below.
	// In the columns the overview below lays out: no more than it has tiles.
	const int32 OverviewBoundTileCount = FMath::Min(ActiveOptions.OverviewTileCount, FilmedClient.DeliveredFrameCount);
	const int32 OverviewBoundCols = FMath::Clamp(ActiveOptions.OverviewGridCols, 1, FMath::Max(1, OverviewBoundTileCount));
	const int64 OverviewPixelBound = (SourceFrameWidth > 0 && SourceFrameHeight > 0 && ActiveOptions.OverviewTileCount > 0)
		? static_cast<int64>(OverviewBoundCols)
			* FMath::Max<int64>(1, FMath::RoundToInt64(static_cast<double>(SourceFrameWidth) * ActiveOptions.OverviewTileHeight / SourceFrameHeight))
			* FMath::DivideAndRoundUp(OverviewBoundTileCount, OverviewBoundCols)
			* static_cast<int64>(ActiveOptions.OverviewTileHeight)
		: 0;
	if (ActiveOptions.OverviewTileCount <= 0)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: no overview sheet -- overview_tiles=%d asks for none",
			ActiveOptions.OverviewTileCount);
	}
	else if (SheetCount <= 1)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: no overview sheet -- %d delivered frames composed into %d dense sheet(s), which already spans the whole run",
			FilmedClient.DeliveredFrameCount, SheetCount);
	}
	else if (SourceFrameWidth <= 0 || SourceFrameHeight <= 0)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: no overview sheet -- the source frame size could not be measured (%dx%d), and an overview fitted to a guessed box would misreport the footage's shape",
			SourceFrameWidth, SourceFrameHeight);
	}
	else if (OverviewPixelBound > MAX_int32)
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: no overview sheet -- %d tiles at height %d in %d columns of this %dx%d source would compose up to %lld pixels, more than one sheet can index (the option bounds assume a source no wider than %d:1); lower overview_tile_height, overview_tiles or overview_cols",
			OverviewBoundTileCount, ActiveOptions.OverviewTileHeight, OverviewBoundCols,
			SourceFrameWidth, SourceFrameHeight, OverviewPixelBound, FPlayCheckBurstOptions::MaxCheckedOverviewSourceAspect);
	}
	else
	{
		// Rounded UP, not down. Rounding down leaves the tail of the run off the root node
		// entirely -- measured on the first 42-frame probe run, where a truncating stride of 3 put
		// the twelfth tile on frame 33 and the last 8 frames, 19% of the shot, appeared nowhere in
		// the one image a reader is told to open first. "Did the thing land" is a question about
		// the END of a shot, so an overview that stops short is worse than a coarser one.
		//
		// The indices are STORED rather than left to be recomputed by a reader: integer division
		// leaves a remainder, and the final tile is anchored on the final delivered frame, so on a
		// run whose frame count is not a multiple of the stride the last tile is not at
		// first + k*stride. DeliveredFrameCount can also be smaller than SortedFilenames.Num() when
		// delivery came up short, and the dense loop above bounds itself the same way.
		int32 OverviewStride = 0;
		ComposedOverviewFrameIndices = ChoosePlayCheckStridedIndices(FilmedClient.DeliveredFrameCount, ActiveOptions.OverviewTileCount, OverviewStride);

		// Fitted to HEIGHT and not to a box. Everywhere else in this function tile_width is a
		// bounding maximum and the composer fits inside it, so a 480-wide box on a 1282x1216
		// source produces a 285-wide tile -- an overview asked for by width would come out a size
		// nobody asked for, which matters when the point of the number is a measured legibility
		// floor.
		const int32 OverviewTileHeight = FMath::Max(1, ActiveOptions.OverviewTileHeight);
		const double OverviewFitScale =
			static_cast<double>(OverviewTileHeight) / SourceFrameHeight;
		const int32 OverviewTileWidth =
			FMath::Max(1, FMath::RoundToInt(SourceFrameWidth * OverviewFitScale));
		// No wider than the tiles it holds: four tiles in a 64-column grid would otherwise be 60 columns
		// of black.
		const int32 OverviewCols = FMath::Clamp(ActiveOptions.OverviewGridCols, 1, FMath::Max(1, ComposedOverviewFrameIndices.Num()));
		const int32 OverviewRows =
			FMath::DivideAndRoundUp(ComposedOverviewFrameIndices.Num(), OverviewCols);
		const int32 OverviewSheetWidth = OverviewCols * OverviewTileWidth;
		const int32 OverviewSheetHeight = OverviewRows * OverviewTileHeight;

		// Opaque black, not SetNumZeroed: zeroed pixels are TRANSPARENT black, so an unused slot
		// in a partial row rendered white or black depending on what the viewer composited it
		// against. This is the same defect the dense sheet buffer above carries its comment for.
		TArray<FColor> OverviewPixels;
		// OverviewPixelBound above has already refused anything larger, so this is the invariant that
		// check exists to hold, not a substitute for it.
		const int64 OverviewPixelCount =
			static_cast<int64>(OverviewSheetWidth) * static_cast<int64>(OverviewSheetHeight);
		checkf(OverviewPixelCount > 0 && OverviewPixelCount <= MAX_int32,
			TEXT("FPlayCheckBurstManager: overview sheet %dx%d (tile %dx%d, grid %dx%d) is %lld pixels -- beyond what one TArray<FColor> can index; lower overview_tile_height or overview_cols"),
			OverviewSheetWidth, OverviewSheetHeight, OverviewTileWidth, OverviewTileHeight,
			OverviewCols, OverviewRows, OverviewPixelCount);
		OverviewPixels.Init(FColor::Black, static_cast<int32>(OverviewPixelCount));

		for (int32 OverviewTileIndex = 0; OverviewTileIndex < ComposedOverviewFrameIndices.Num(); ++OverviewTileIndex)
		{
			const int32 GlobalFrameIndex = ComposedOverviewFrameIndices[OverviewTileIndex];
			TArray<FColor> OverviewSrcPixels;
			int32 OverviewSrcWidth = 0;
			int32 OverviewSrcHeight = 0;
			FString OverviewLoadError;
			if (!LoadPlayCheckComposeFrame(ImageWrapperModule, Mp4Frames, FilmedClient, SortedFilenames[GlobalFrameIndex], OverviewSrcPixels,
				OverviewSrcWidth, OverviewSrcHeight, OverviewLoadError))
			{
				UE_LOGF(LogPlayCheck, Error, "FPlayCheckBurstManager::ComposeContactSheetsNative: overview %ls", *OverviewLoadError);
				return false;
			}

			TArray<FColor> OverviewTilePixels;
			OverviewTilePixels.SetNumUninitialized(OverviewTileWidth * OverviewTileHeight);
			const FImageView OverviewSrcView(
				OverviewSrcPixels.GetData(), OverviewSrcWidth, OverviewSrcHeight, EGammaSpace::sRGB);
			const FImageView OverviewDstView(
				OverviewTilePixels.GetData(), OverviewTileWidth, OverviewTileHeight, EGammaSpace::sRGB);
			FImageCore::ResizeImage(OverviewSrcView, OverviewDstView);

			// The frame index and NOTHING else -- no world clock, no camera line. The stamp scale
			// is derived from the tile width exactly as the dense tile's is, and at an overview
			// tile of roughly 190px that derivation is 1, where the dense sheet's already-truncated
			// two-line stamp would not survive. The overview's job is NAVIGATION: five characters
			// is what fits and what is needed, and a line that overruns a tile does not look
			// broken, it just loses its tail off the edge silently.
			if (ActiveOptions.bTimecode)
			{
				const FString OverviewStamp = FString::Printf(TEXT("F%04d"), GlobalFrameIndex);
				const int32 OverviewStampScale = FMath::Clamp(OverviewTileWidth / 140, 1, 4);
				AccumulateGlyphMisses(TileGlyphMisses, PlayCheckTimecodeFont::DrawText(
					OverviewTilePixels, OverviewTileWidth, OverviewTileHeight,
					OverviewStampScale, OverviewStampScale,
					OverviewStamp, OverviewStampScale, SheetGlyphAtlas.Get()), OverviewStamp);
			}

			const int32 OverviewCol = OverviewTileIndex % OverviewCols;
			const int32 OverviewRow = OverviewTileIndex / OverviewCols;
			const int32 OverviewDstOriginX = OverviewCol * OverviewTileWidth;
			const int32 OverviewDstOriginY = OverviewRow * OverviewTileHeight;
			for (int32 RowIndex = 0; RowIndex < OverviewTileHeight; ++RowIndex)
			{
				const int32 DstOffset =
					(OverviewDstOriginY + RowIndex) * OverviewSheetWidth + OverviewDstOriginX;
				const int32 SrcOffset = RowIndex * OverviewTileWidth;
				FMemory::Memcpy(
					&OverviewPixels[DstOffset],
					&OverviewTilePixels[SrcOffset],
					static_cast<SIZE_T>(OverviewTileWidth) * sizeof(FColor));
			}
		}

		// A leaf that cannot be confused with a dense sheet, by a reader or by a filename glob.
		const FString OverviewFilename = TEXT("overview_sheet.png");
		const FString OverviewPath = FilmedClient.OutputDirectory / OverviewFilename;
		const TSharedPtr<IImageWrapper> OverviewWriter =
			ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		check(OverviewWriter.IsValid());
		const bool bOverviewSetOk = OverviewWriter->SetRaw(
			OverviewPixels.GetData(),
			static_cast<int64>(OverviewPixels.Num()) * 4,
			OverviewSheetWidth, OverviewSheetHeight, ERGBFormat::BGRA, 8);
		ensure(bOverviewSetOk);
		const TArray64<uint8>& OverviewCompressed = OverviewWriter->GetCompressed(/*Quality=*/ 0);
		if (!FFileHelper::SaveArrayToFile(OverviewCompressed, *OverviewPath))
		{
			UE_LOGF(LogPlayCheck, Error,
				"FPlayCheckBurstManager::ComposeContactSheetsNative: overview SaveArrayToFile failed %ls",
				*OverviewPath);
			return false;
		}

		ComposedOverviewSheetFilename = OverviewFilename;
		ComposedOverviewStride = OverviewStride;
		ComposedOverviewTileWidth = OverviewTileWidth;
		ComposedOverviewTileHeight = OverviewTileHeight;
		ComposedOverviewGridCols = OverviewCols;
		ComposedOverviewGridRows = OverviewRows;

		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager::ComposeContactSheetsNative: wrote %ls (stride %d, %d tiles, frames %d..%d of %d delivered, grid %dx%d, tile %dx%d, sheet %dx%d)",
			*OverviewPath, ComposedOverviewStride, ComposedOverviewFrameIndices.Num(),
			ComposedOverviewFrameIndices[0], ComposedOverviewFrameIndices.Last(), FilmedClient.DeliveredFrameCount,
			OverviewCols, OverviewRows, OverviewTileWidth, OverviewTileHeight,
			OverviewSheetWidth, OverviewSheetHeight);
	}

	PlayCheckTimecodeFont::ReportGlyphMisses(
		TileGlyphMisses, TEXT("the contact-sheet tile stamp pass"));
	return true;
}

int32 FPlayCheckBurstManager::ComputePlaybackFps() const
{
	if (ActiveOptions.PlaybackFpsRequested > 0)
	{
		return ActiveOptions.PlaybackFpsRequested;
	}
	// Fixed-timestep capture advances exactly 1/FixedFps per tick and keeps one tick in every Every, so
	// playing back at FixedFps/Every reproduces real time; at FixedFps an every=2 run played twice as
	// fast as it was filmed. Rounded to a whole rate, which is exact whenever Every divides FixedFps. An
	// explicit opts.playback_fps still wins above (slow/fast-mo playback).
	if (ActiveOptions.bFixedTimestep)
	{
		const int32 Stride = FMath::Max(1, ActiveOptions.IntervalRenderFrames);
		return FMath::Max(1, FMath::RoundToInt(static_cast<double>(FMath::Max(1, ActiveOptions.FixedFps)) / Stride));
	}
	// clamp(slomo_factor * 30, 1, 30)
	const float Raw = ActiveOptions.SlomoFactor * 30.0f;
	return FMath::Clamp(FMath::RoundToInt(Raw), 1, 30);
}

int32 FPlayCheckBurstManager::ComputeRunPlaybackFps() const
{
	return ActiveOptions.bRealtime ? FMath::Max(1, ActiveOptions.RecordFps) : bGpuRecorderRun ? RecorderFps : ComputePlaybackFps();
}

void FPlayCheckBurstManager::RestoreFixedTimestepIfEngaged()
{
	if (!bFixedTimestepEngaged)
	{
		return;
	}
	FApp::SetUseFixedTimeStep(bPriorUseFixedTimeStep);
	FApp::SetFixedDeltaTime(PriorFixedDeltaTime);
	bFixedTimestepEngaged = false;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: restored fixed timestep to prior state (use_fixed=%d dt=%.6fs)",
		bPriorUseFixedTimeStep ? 1 : 0, PriorFixedDeltaTime);
}

void FPlayCheckBurstManager::RestoreTimeDilationIfEngaged()
{
	if (!bTimeDilationEngaged)
	{
		return;
	}
	AWorldSettings* const WorldSettings = TimeDilationWorldSettings.Get();
	// Every exit path, a world teardown included (OnWorldBeginTearDown aborts or, for a run past its
	// capture, restores while the world still exists), restores before the world goes, so a missing
	// world here is a missed restore path. The other slowed worlds below are handed back either way, so
	// none of them stays slowed for the rest of the session.
	if (ensureMsgf(WorldSettings != nullptr,
		TEXT("FPlayCheckBurstManager: the dilated world's settings were gone before the capture restored its time dilation")))
	{
		// The last reading of the run, taken while the flag still says what the world should hold.
		SampleWorldTimeDilation(/*bFilmingTick=*/false);
		bTimeDilationEngaged = false;

		// Ownership-checked, like the director's near clip plane: writing the prior value back over a
		// dilation the game set during the run would silently undo game state the game never asked
		// PlayCheck to touch, and the game could not detect it.
		const float LiveTimeDilation = WorldSettings->TimeDilation;
		if (FMath::IsNearlyEqual(LiveTimeDilation, AppliedTimeDilation))
		{
			const float RestoredTimeDilation = WorldSettings->SetTimeDilation(PriorTimeDilation);
			TimeDilationRestoreOutcome = TEXT("restored");
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: restored time dilation to %.4f (found at Begin: %.4f; the world still held the %.4f this capture set)",
				RestoredTimeDilation, PriorTimeDilation, AppliedTimeDilation);
		}
		else
		{
			TimeDilationRestoreOutcome = TEXT("left_game_value");
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: the world's time dilation is %.4f, not the %.4f this capture set, so the game changed it during the run and owns it now -- left at %.4f rather than restored to the %.4f found at Begin",
				LiveTimeDilation, AppliedTimeDilation, LiveTimeDilation, PriorTimeDilation);
		}
	}
	else
	{
		bTimeDilationEngaged = false;
		TimeDilationRestoreOutcome = TEXT("world_gone");
	}

	// Every other world this run slowed, each handed back on the same ownership rule. A world gone before
	// its restore has nothing left to restore: a client or standalone world that left the session took its
	// dilation with it.
	for (FPlayCheckAdditionalSlowedWorld& SlowedWorld : AdditionalSlowedWorlds)
	{
		const TCHAR* const WorldKind = SlowedWorld.bClientWorld ? TEXT("client") : TEXT("authority");
		AWorldSettings* const SlowedSettings = SlowedWorld.WorldSettings.Get();
		if (SlowedSettings == nullptr)
		{
			SlowedWorld.RestoreOutcome = TEXT("world_gone");
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: %ls world %ls was gone before its time dilation was restored", WorldKind, *SlowedWorld.WorldName);
			continue;
		}
		if (FMath::IsNearlyEqual(SlowedSettings->TimeDilation, SlowedWorld.AppliedTimeDilation))
		{
			SlowedSettings->SetTimeDilation(SlowedWorld.PriorTimeDilation);
			SlowedWorld.RestoreOutcome = TEXT("restored");
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckBurstManager: restored time dilation of %ls world %ls to %.4f", WorldKind, *SlowedWorld.WorldName, SlowedWorld.PriorTimeDilation);
		}
		else
		{
			SlowedWorld.RestoreOutcome = TEXT("left_game_value");
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %ls world %ls runs time dilation %.4f, not the %.4f this capture set -- the game changed it during the run and owns it now, so it is left in place",
				WorldKind, *SlowedWorld.WorldName, SlowedSettings->TimeDilation, SlowedWorld.AppliedTimeDilation);
		}
	}
}

void FPlayCheckBurstManager::SampleWorldTimeDilation(const bool bFilmingTick)
{
	if (!bTimeDilationObserved)
	{
		return;
	}
	bool bAnyFilmedWorldOffExpected = false;
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		const AWorldSettings* const FilmedSettings = FilmedClient.FilmedWorldSettings.Get();
		// Filming ticks and the restore both run while every filmed world lives: a teardown of a filmed
		// world aborts the run, or restores the timing overrides of a run past its capture, before it goes.
		if (!ensureMsgf(FilmedSettings != nullptr,
			TEXT("FPlayCheckBurstManager: player %d's world settings were gone while the capture was still observing its time dilation"),
			FilmedClient.Player.Number))
		{
			continue;
		}
		const float LiveTimeDilation = FilmedSettings->TimeDilation;
		if (bFilmingTick && !FilmedClient.bFilmingTickSampled)
		{
			FilmedClient.bFilmingTickSampled = true;
			FilmedClient.ObservedTimeDilationMin = LiveTimeDilation;
			FilmedClient.ObservedTimeDilationMax = LiveTimeDilation;
		}
		FilmedClient.ObservedTimeDilationMin = FMath::Min(FilmedClient.ObservedTimeDilationMin, LiveTimeDilation);
		FilmedClient.ObservedTimeDilationMax = FMath::Max(FilmedClient.ObservedTimeDilationMax, LiveTimeDilation);

		const float ExpectedTimeDilation = GetExpectedTimeDilation(FilmedClient);
		const bool bOffExpected = !FMath::IsNearlyEqual(LiveTimeDilation, ExpectedTimeDilation);
		if (bFilmingTick && bOffExpected)
		{
			++FilmedClient.FilmingTicksOffExpectedTimeDilation;
			bAnyFilmedWorldOffExpected = true;
		}
		if (!FilmedClient.bTimeDilationChangeLogged && bOffExpected)
		{
			FilmedClient.bTimeDilationChangeLogged = true;
			if (FilmedClient.SlowedWorldName == FilmedClient.FilmedWorldName)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: the world's time dilation changed during the capture -- %.4f on player %d's world %ls where the capture %ls %.4f, so the game set it; frames from here on were not filmed at that value, and manifest.json's time_dilation records the observed range (said once per client)",
					LiveTimeDilation, FilmedClient.Player.Number, *FilmedClient.FilmedWorldName,
					bTimeDilationSetByCapture ? TEXT("set") : TEXT("found"), ExpectedTimeDilation);
			}
			else
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: the filmed world %ls (player %d) runs time dilation %.4f where the capture %ls %.4f on world %ls -- the server's value has not replicated yet, or the game set its own on either world; manifest.json's time_dilation records the filmed range and counts the filming ticks off that value (said once per client)",
					*FilmedClient.FilmedWorldName, FilmedClient.Player.Number, LiveTimeDilation,
					bTimeDilationSetByCapture ? TEXT("set") : TEXT("found"), ExpectedTimeDilation, *FilmedClient.SlowedWorldName);
			}
		}
	}
	if (bAnyFilmedWorldOffExpected)
	{
		++FilmingTicksOffExpectedTimeDilation;
	}
}

void FPlayCheckBurstManager::OnCameraShotEnded(const UPlayCheckCameraDirectorSubsystem& Director, const FPlayCheckShotEnd& ShotEnd)
{
	// Once the run stops filming, an end changes nothing it holds.
	if (!IsCapturing())
	{
		return;
	}
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Player.World.Get() != Director.GetWorld())
		{
			continue;
		}
		FilmedClient.ShotsEnded.AddDefaulted_GetRef().End = ShotEnd;
		// Not a warning: a shot that ends after the last frame is filmed changed nothing filmed, and the run's record leaves
		// it out.
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: token=%llu -- player %d's staged shot of '%ls' ended while the run filmed (%ls) after %d frames / %.3f world seconds, against a budget of %d frames / %.3f world seconds, at engine frame %lld (%ls its camera update)",
			ActiveRunToken, FilmedClient.Player.Number, *ShotEnd.Progress.SubjectId, *ShotEnd.Reason, ShotEnd.Progress.FramesElapsed,
			ShotEnd.Progress.ElapsedWorldSeconds, ShotEnd.Progress.BudgetFrames, ShotEnd.Progress.BudgetSeconds, ShotEnd.EngineFrame,
			ShotEnd.bEndedBeforeCameraUpdate ? TEXT("before") : TEXT("after"));
	}
}

float FPlayCheckBurstManager::GetExpectedTimeDilation(const FPlayCheckFilmedClient& FilmedClient) const
{
	if (!bTimeDilationSetByCapture)
	{
		return FilmedClient.TimeDilationFoundAtBegin;
	}
	return FilmedClient.GoverningSlowedWorldIndex == INDEX_NONE
		? AppliedTimeDilation
		: AdditionalSlowedWorlds[FilmedClient.GoverningSlowedWorldIndex].AppliedTimeDilation;
}

void FPlayCheckBurstManager::ReassertFrameLimits()
{
	for (int32 LimitIndex = 0; LimitIndex < UE_ARRAY_COUNT(PlayCheckFrameLimitCVars); ++LimitIndex)
	{
		const uint32 LimitBit = 1u << LimitIndex;
		if ((FrameLimitConsoleHeldMask & LimitBit) != 0)
		{
			continue;
		}
		const FPlayCheckFrameLimitCVar& Limit = PlayCheckFrameLimitCVars[LimitIndex];
		IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(Limit.Name);
		if (CVar == nullptr || CVar->GetFloat() == FCString::Atof(Limit.Value))
		{
			continue;
		}
		const FString DriftedValue = CVar->GetString();
		// Set at console priority while the run films (typed at the console, or written by a game over an earlier console
		// value): it outranks the override for the rest of the run, and a set would only be refused and logged.
		if ((CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole)
		{
			FrameLimitConsoleHeldMask |= LimitBit;
			FrameLimitsHeldByConsole.Add(FString::Printf(TEXT("%s=%s"), Limit.Name, *DriftedValue));
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %ls was set to %ls at console priority while the capture films, which outranks the capture's %ls -- the rest of the run films under that limit (token %llu)",
				Limit.Name, *DriftedValue, Limit.Value, ActiveRunToken);
			continue;
		}
		// Something wrote the limit back while the run films -- game settings applying a frame cap, or a
		// frame-locked sequence, write at the priority the variable already holds. Re-setting under PlayCheck's tag moves its
		// entry to the end of that priority's list, which is the one that wins.
		CVar->Set(Limit.Value, ECVF_SetByTemp, ThrottleCVarTag);
		if ((FrameLimitDriftWarnedMask & LimitBit) == 0)
		{
			FrameLimitDriftWarnedMask |= LimitBit;
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %ls was changed to %ls while the capture films; set back to %ls (now %ls, token %llu; said once per run)",
				Limit.Name, *DriftedValue, Limit.Value, *CVar->GetString(), ActiveRunToken);
		}
	}
}

void FPlayCheckBurstManager::OnLightingSettle(const FString& Reason, const int64 FirstEngineFrame)
{
	// Begin runs with the state still Idle. Once filming has ended no frame is left for a new settle to change.
	if (State != EPlayCheckBurstState::Idle && !IsCapturing())
	{
		return;
	}
	// Every settle while the run films is recorded, whoever requested it (this capture, a StartSession still finishing,
	// a client leaving Headless), since the recipe changes the lighting of every filmed world. While a window is open a
	// restart for the same reason continues it; another reason closes it where the new one starts.
	if (!LightingSettleWindows.IsEmpty() && LightingSettleWindows.Last().EndEngineFrame == MAX_int64)
	{
		FLightingSettleWindow& Open = LightingSettleWindows.Last();
		if (Open.Reason == Reason)
		{
			return;
		}
		Open.EndEngineFrame = FMath::Max(Open.FirstEngineFrame + 1, FirstEngineFrame);
	}
	LightingSettleWindows.Add({ FirstEngineFrame, MAX_int64, Reason });
	// A settle during a held warm-up delays frame 0 instead, so it changes no saved frame and needs no warning.
	if (Reason != TEXT("capture_start") && !IsWarmupHeldForLightingSettle() && !bLightingSettleWarned)
	{
		// Logged while the run films, so the run's log tally counts it and the result's logTopMessages (its ten
		// loudest messages) normally shows it; the manifest's flags are the record. Once per run.
		bLightingSettleWarned = true;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: lighting re-settled mid-capture (%ls); frames rendered while it settled carry \"lighting_unsettled\" in manifest.json frame_timings[] -- judge lighting from the other frames",
			*Reason);
	}
}

void FPlayCheckBurstManager::OnLightingSettleEnded(const int64 EndEngineFrame)
{
	// A settle still running when filming ended stays open-ended: it ran past the run's last frame.
	if ((State != EPlayCheckBurstState::Idle && !IsCapturing()) || LightingSettleWindows.IsEmpty()
		|| LightingSettleWindows.Last().EndEngineFrame != MAX_int64)
	{
		return;
	}
	FLightingSettleWindow& Window = LightingSettleWindows.Last();
	Window.EndEngineFrame = FMath::Max(Window.FirstEngineFrame + 1, EndEngineFrame);
}

void FPlayCheckBurstManager::EndLightingSettle()
{
	// The shared settle hands its cvars back on its own; the run only stops listening. A window still open stays
	// open-ended (null in the manifest): the settle ran past the run's last frame.
	if (LightingLevelAddedHandle.IsValid())
	{
		FWorldDelegates::LevelAddedToWorld.Remove(LightingLevelAddedHandle);
		LightingLevelAddedHandle.Reset();
	}
	if (LightingSettleHandle.IsValid())
	{
		UE::PlayCheck::LightingSettle::OnSettle().Remove(LightingSettleHandle);
		LightingSettleHandle.Reset();
	}
	if (LightingSettleEndedHandle.IsValid())
	{
		UE::PlayCheck::LightingSettle::OnSettleEnded().Remove(LightingSettleEndedHandle);
		LightingSettleEndedHandle.Reset();
	}
}

void FPlayCheckBurstManager::OnLevelAddedToWorld(ULevel* const Level, UWorld* const World)
{
	// IsCapturing, not Capturing: during FlushingFrames the final frame may still be drawn, with the new level in it.
	if (!IsCapturing() || World == nullptr)
	{
		return;
	}
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Player.World.Get() == World)
		{
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: level '%ls' streamed into player %d's world mid-capture -- re-settling lighting (token %llu)",
				Level != nullptr ? *Level->GetPackage()->GetName() : TEXT("?"), FilmedClient.Player.Number, ActiveRunToken);
			UE::PlayCheck::LightingSettle::Request(TEXT("level_streamed"), { World });
			return;
		}
	}
}

bool FPlayCheckBurstManager::IsWarmupHeldForLightingSettle() const
{
	// With settle_lighting on, until the first frame is requested, a non-Realtime run's warm-up waits for any settle running
	// (bounded, see WarmupHoldStartSeconds). With it off the run films Lumen as it is, and flags the frames a
	// settle spans. A Realtime recorder counts its own warm-up and cannot be held.
	return ActiveOptions.bSettleLighting && !ActiveOptions.bRealtime && RequestedFrameCount == 0
		&& (WarmupHoldStartSeconds == 0.0 || FPlatformTime::Seconds() - WarmupHoldStartSeconds < MaxWarmupHoldSeconds)
		&& UE::PlayCheck::LightingSettle::IsActive();
}

const FString* FPlayCheckBurstManager::FindLightingUnsettledReason(const double EngineFrame) const
{
	// A row without an engine frame (-1) falls in no window. A Realtime frame lands in capture_start's only when that
	// settle ran past the recorder's first frame.
	const int64 Frame = static_cast<int64>(EngineFrame);
	for (const FLightingSettleWindow& Window : LightingSettleWindows)
	{
		if (Frame >= Window.FirstEngineFrame && Frame < Window.EndEngineFrame)
		{
			return &Window.Reason;
		}
	}
	return nullptr;
}

void FPlayCheckBurstManager::RestoreThrottleIfEngaged()
{
	EndLightingSettle();
	if (!bThrottleOverrideEngaged)
	{
		return;
	}
	for (int32 LimitIndex = 0; LimitIndex < UE_ARRAY_COUNT(PlayCheckFrameLimitCVars); ++LimitIndex)
	{
		const FPlayCheckFrameLimitCVar& Limit = PlayCheckFrameLimitCVars[LimitIndex];
		if (IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(Limit.Name))
		{
			CVar->Unset(ECVF_SetByTemp, ThrottleCVarTag);
			// UEngine::SetMaxFPS, which game settings apply through, writes at whatever priority the
			// variable holds -- temporary, while a capture holds it -- and under no tag, so its value
			// outlives the unset above. A game's own value stays; say so, unless it was already there
			// before this run.
			if ((CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByTemp)
			{
				const float CaptureValue = FCString::Atof(Limit.Value);
				if (CVar->GetFloat() == CaptureValue && FCString::Atof(*FrameLimitPriorValues[LimitIndex]) != CaptureValue)
				{
					// The capture's own value, saved by something during the run and written back before it
					// ended (Sequencer's frame lock saves and restores the max FPS this way). Left in place, a
					// 10000 t.MaxFPS would outlive the capture and keep every frame-rate cap lifted.
					CVar->Set(*FrameLimitPriorValues[LimitIndex], ECVF_SetByTemp);
					UE_LOGF(LogPlayCheck, Warning,
						"FPlayCheckBurstManager: %ls still held the capture's own %ls after the restore -- something saved it during the run and wrote it back; set to the %ls found at Begin (now %ls)",
						Limit.Name, Limit.Value, *FrameLimitPriorValues[LimitIndex], *CVar->GetString());
				}
				else if ((FrameLimitPriorTempMask & (1u << LimitIndex)) == 0)
				{
					UE_LOGF(LogPlayCheck, Warning,
						"FPlayCheckBurstManager: %ls was set at temporary priority by something else during the capture; it is left at %ls rather than handed back to its source",
						Limit.Name, *CVar->GetString());
				}
			}
		}
	}
#if WITH_EDITOR
	if (GEditor != nullptr && EditorThrottleOptOutHandle.IsValid())
	{
		GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([this](const UEditorEngine::FShouldDisableCPUThrottling& OptOut)
		{
			return OptOut.GetHandle() == EditorThrottleOptOutHandle;
		});
	}
	EditorThrottleOptOutHandle.Reset();
#endif
	FSlateThrottleManager::Get().DisableThrottle(false);
	bThrottleOverrideEngaged = false;
	FString RestoredCVars;
	for (const FPlayCheckFrameLimitCVar& Limit : PlayCheckFrameLimitCVars)
	{
		if (const IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(Limit.Name))
		{
			RestoredCVars += FString::Printf(TEXT(" %s=%s"), Limit.Name, *CVar->GetString());
		}
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: restored throttling and frame-rate limits (%ls)", *RestoredCVars.TrimStart());
}

void FPlayCheckBurstManager::LaunchMp4Encode()
{
	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	check(!Mp4Encode.IsValid());
	check(FilmedClient.CapturedFrameFilenames.Num() > 0);
	check(ResolvedPlaybackFpsUsed > 0);

	// The same capture order manifest.json's frames[] and the composer walk, so the mp4's frame N is
	// the manifest's frames[N].
	TArray<FString> SortedFilenames = FilmedClient.CapturedFrameFilenames;
	SortCaptureFrameFilenames(SortedFilenames);
	// A backfill's manifest may list more frames than it delivered; the mp4 holds the delivered ones.
	check(FilmedClient.DeliveredFrameCount <= SortedFilenames.Num());
	SortedFilenames.SetNum(FilmedClient.DeliveredFrameCount);
	TArray<FString> FramePaths;
	FramePaths.Reserve(SortedFilenames.Num());
	for (const FString& Filename : SortedFilenames)
	{
		FramePaths.Add(FilmedClient.OutputDirectory / Filename);
	}

	const FString Mp4OutPath = FPaths::ConvertRelativePathToFull(FilmedClient.OutputDirectory / FString::Printf(TEXT("%s.mp4"), *ActiveTag));
	bMp4EncodeAttempted = true;

	IImageWrapperModule* const ImageWrapperModule =
		&FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));

	Mp4Encode = MakeUnique<FPlayCheckMp4EncodeInFlight>();
	Mp4Encode->Mp4Path = Mp4OutPath;
	Mp4Encode->FrameCount = FramePaths.Num();
	const TSharedRef<std::atomic<bool>> bCancelRequested = Mp4Encode->bCancelRequested;
	const int32 Fps = ResolvedPlaybackFpsUsed;

	Mp4Encode->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[FramePaths = MoveTemp(FramePaths), Mp4OutPath, Fps, ImageWrapperModule, bCancelRequested]()
		{
			const auto ProduceFrame = [&FramePaths, ImageWrapperModule](const int32 FrameIndex, TArray<FColor>& OutPixels,
				int32& OutWidth, int32& OutHeight, FString& OutError) -> bool
			{
				return DecodePlayCheckPngToBgra(*ImageWrapperModule, FramePaths[FrameIndex], OutPixels, OutWidth, OutHeight, OutError);
			};
			return UE::PlayCheck::EncodeFrameSequence(Mp4OutPath, FramePaths.Num(), Fps, PlayCheckMp4KeyframeIntervalFrames,
				ProduceFrame, *bCancelRequested);
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);

	State = EPlayCheckBurstState::EncodingMp4;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::LaunchMp4Encode: encoding %d frames @ %d fps (GOP %d) on a worker task -> %ls (token %llu)",
		Mp4Encode->FrameCount, Fps, PlayCheckMp4KeyframeIntervalFrames, *Mp4OutPath, ActiveRunToken);
}

FString FPlayCheckBurstManager::ResolveMp4CodecLabel() const
{
	// Each client of a Realtime run chose its own encoder.
	if (UsesRecorders() && !bBackfillRun && FilmedClients.IsValidIndex(PipelineClientIndex))
	{
		return PipelineClient().bRealtimeSoftwareEncode ? TEXT("h264_mf") : TEXT("nvenc_h264");
	}
	if (!Mp4CodecLabelOverride.IsEmpty())
	{
		return Mp4CodecLabelOverride;
	}
	return bMp4EncodeAttempted ? TEXT("h264_mf") : TEXT("none");
}

// Writes a text file atomically, in Encoding: written to <path>.tmp, the prior file moved aside rather than
// deleted, then the new one moved into place. False, logged, when any step fails; the new text is then in
// the .tmp.
static bool SavePlayCheckTextFileAtomically(const FString& Text, const FString& Path, const FFileHelper::EEncodingOptions Encoding)
{
	const FString Filename = FPaths::GetCleanFilename(Path);
	// Atomic write: temp + rename so partial files are never observable.
	const FString TempPath = Path + TEXT(".tmp");
	// The run directory may be read-only or gone (a backfill writes into the caller's), so a failed write is logged and
	// returned rather than asserted, and the caller decides what it costs: a manifest that cannot be written fails the
	// run, an index that cannot be written is not published.
	if (!FFileHelper::SaveStringToFile(Text, *TempPath, Encoding))
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager: could not write %ls -- is the run directory writable?", *TempPath);
		return false;
	}
	// The prior file is moved aside, never deleted, until the new one is in place. Deleting it
	// first left a backfilled run with NO manifest whenever the rename then failed (the fresh .tmp
	// momentarily held by an indexer or antivirus), and on a backfill that file was the original
	// record of a filmed run. On failure the prior one is put back and the new one stays in the .tmp.
	IPlatformFile& Pf = FPlatformFileManager::Get().GetPlatformFile();
	const FString BackupPath = Path + TEXT(".bak");
	Pf.DeleteFile(*BackupPath);
	const bool bPriorFileSetAside = Pf.FileExists(*Path) && Pf.MoveFile(*BackupPath, *Path);
	if (Pf.FileExists(*Path))
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager: could not move the existing %ls aside -- is it read-only or held open? It is left as it was; the new %ls is in %ls",
			*Path, *Filename, *TempPath);
		return false;
	}
	if (!Pf.MoveFile(*Path, *TempPath))
	{
		const bool bPriorFileRestored = bPriorFileSetAside && Pf.MoveFile(*Path, *BackupPath);
		const FString PriorFileFate = !bPriorFileSetAside ? FString(TEXT("absent (a new run)"))
			: bPriorFileRestored ? FString(TEXT("put back")) : FString::Printf(TEXT("left in %s.bak"), *Filename);
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager: could not move %ls into place as %ls -- the new %ls is in %ls; the prior %ls was %ls",
			*TempPath, *Path, *Filename, *TempPath, *Filename, *PriorFileFate);
		return false;
	}
	if (bPriorFileSetAside)
	{
		Pf.DeleteFile(*BackupPath);
	}
	return true;
}

// Writes a manifest atomically: serialized to <path>.tmp, the prior manifest moved aside rather than
// deleted, then the new one moved into place. False, logged, when any step fails; the new manifest is then
// in the .tmp.
static bool SavePlayCheckManifestJson(const TSharedRef<FJsonObject>& JsonObj, const FString& ManifestPath)
{
	FString OutputString;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	FJsonSerializer::Serialize(JsonObj, Writer);
	return SavePlayCheckTextFileAtomically(OutputString, ManifestPath, FFileHelper::EEncodingOptions::AutoDetect);
}

// Writes FilmedClient's mp4_frames.jsonl to IndexPath, atomically: one line per frame of its mp4, with the still that
// shows each frame and, when bWithInput, the input state on each frame's engine frame. False, logged, when the write
// fails. Always UTF-8 without a BOM, so a non-ASCII still name or subject id never turns the lines into UTF-16.
static bool WritePlayCheckMp4FrameIndex(const FPlayCheckFilmedClient& FilmedClient, const bool bWithInput, const FString& IndexPath,
	const uint64 RunToken)
{
	// One present makes at most one still, but Slate can go on presenting while the engine frame stands still (a modal or
	// slow-task dialog during play), so two stills can show one engine frame. The earlier one, in name order, is linked.
	// A recorder run's rows are its mp4's frames; its stills are the ones written beside it.
	TArray<FString> StillFilenames = FilmedClient.bRecorderRows ? FilmedClient.RecorderStillFilenames.Array()
		: FilmedClient.bFramePngsDropped ? TArray<FString>() : FilmedClient.CapturedFrameFilenames;
	SortCaptureFrameFilenames(StillFilenames);
	TMap<int64, FString> StillByEngineFrame;
	StillByEngineFrame.Reserve(StillFilenames.Num());
	int32 StillsSharingAnEngineFrame = 0;
	for (const FString& StillFilename : StillFilenames)
	{
		const int64* const StillEngineFrame = FilmedClient.RealtimeStillEngineFrameByFilename.Find(StillFilename);
		if (StillEngineFrame == nullptr)
		{
			continue;
		}
		if (StillByEngineFrame.Contains(*StillEngineFrame))
		{
			++StillsSharingAnEngineFrame;
			continue;
		}
		StillByEngineFrame.Add(*StillEngineFrame, StillFilename);
	}
	if (StillsSharingAnEngineFrame > 0)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %d of player %d's realtime stills show an engine frame an earlier still already shows -- the engine frame stood still while Slate presented; %ls links the earlier one (token %llu)",
			StillsSharingAnEngineFrame, FilmedClient.Player.Number, *IndexPath, RunToken);
	}

	// Derived over the mp4 frames' own engine frames: a separate result, never FilmedClient.InputFrames, the rows' cache,
	// which is sized to and ordered by the rows.
	TArray<int64> EngineFrames;
	EngineFrames.Reserve(FilmedClient.RealtimeMp4Frames.Num());
	for (const FPlayCheckMp4Frame& Mp4Frame : FilmedClient.RealtimeMp4Frames)
	{
		EngineFrames.Add(Mp4Frame.EngineFrame >= 0 ? Mp4Frame.EngineFrame : INDEX_NONE);
	}
	const FPlayCheckInputFrames IndexInputFrames = bWithInput
		? UE::PlayCheck::DeriveInputFrames(FilmedClient.InputRecord, EngineFrames, 0)
		: FPlayCheckInputFrames();

	const FString Lines = UE::PlayCheck::MakeMp4FrameLines(FilmedClient.RealtimeMp4Frames, StillByEngineFrame,
		bWithInput ? &FilmedClient.InputRecord : nullptr, bWithInput ? &IndexInputFrames : nullptr);
	if (!SavePlayCheckTextFileAtomically(Lines, IndexPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}

	int64 FirstEngineFrame = -1;
	int64 LastEngineFrame = -1;
	int32 FramesWithReadings = 0;
	int32 FramesWithInputState = 0;
	int32 FramesShowingStill = 0;
	for (const FPlayCheckMp4Frame& Mp4Frame : FilmedClient.RealtimeMp4Frames)
	{
		if (Mp4Frame.Readings.IsSet())
		{
			++FramesWithReadings;
		}
		if (Mp4Frame.EngineFrame < 0)
		{
			continue;
		}
		if (FirstEngineFrame < 0)
		{
			FirstEngineFrame = Mp4Frame.EngineFrame;
		}
		LastEngineFrame = Mp4Frame.EngineFrame;
		if (bWithInput)
		{
			++FramesWithInputState;
		}
		if (StillByEngineFrame.Contains(Mp4Frame.EngineFrame))
		{
			++FramesShowingStill;
		}
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: wrote %ls -- %d mp4 frame(s) of player %d, engine frames %lld..%lld, %d with readings, %d with input state, %d showing a still (token %llu)",
		*IndexPath, FilmedClient.RealtimeMp4Frames.Num(), FilmedClient.Player.Number, FirstEngineFrame, LastEngineFrame, FramesWithReadings,
		FramesWithInputState, FramesShowingStill, RunToken);
	return true;
}

FPlayCheckTimeDilationRecord FPlayCheckBurstManager::MakeTimeDilationRecord(const FPlayCheckFilmedClient& FilmedClient) const
{
	check(bTimeDilationObserved);
	const float ExpectedTimeDilation = GetExpectedTimeDilation(FilmedClient);
	FPlayCheckTimeDilationRecord Record;
	Record.bSetByCapture = bTimeDilationSetByCapture;
	Record.FoundAtBegin = FilmedClient.TimeDilationFoundAtBegin;
	Record.Applied = ExpectedTimeDilation;
	Record.ObservedMin = FilmedClient.ObservedTimeDilationMin;
	Record.ObservedMax = FilmedClient.ObservedTimeDilationMax;
	Record.bHeldForWholeRun = FMath::IsNearlyEqual(FilmedClient.ObservedTimeDilationMin, ExpectedTimeDilation)
		&& FMath::IsNearlyEqual(FilmedClient.ObservedTimeDilationMax, ExpectedTimeDilation);
	Record.FilmingTicksOffExpected = FilmedClient.FilmingTicksOffExpectedTimeDilation;
	Record.FilmedWorld = FilmedClient.FilmedWorldName;
	Record.SlowedWorld = FilmedClient.SlowedWorldName;
	// The governing world's own restore: the run's slowed world's, or, for a client governed by another slowed
	// world, that world's.
	Record.Restore = bTimeDilationSetByCapture && FilmedClient.GoverningSlowedWorldIndex != INDEX_NONE
		? AdditionalSlowedWorlds[FilmedClient.GoverningSlowedWorldIndex].RestoreOutcome
		: TimeDilationRestoreOutcome;
	return Record;
}

TSharedPtr<FJsonValue> FPlayCheckBurstManager::MakeTimeDilationJson(const FPlayCheckFilmedClient& FilmedClient) const
{
	// slomo_factor is the REQUEST. What the world actually ran at is here: a game can set its own
	// dilation during a run, the world can clamp the request, and a game's own dilation at Begin
	// stands when slomo is 1. Null for a realtime run, which observes nothing per frame, and for a
	// backfill of a manifest that predates the record.
	if (bBackfillRun)
	{
		if (ReloadedTimeDilationRecord.IsValid())
		{
			return MakeShared<FJsonValueObject>(ReloadedTimeDilationRecord);
		}
		else
		{
			return MakeShared<FJsonValueNull>();
		}
	}
	else if (bTimeDilationObserved)
	{
		return MakeTimeDilationRecordJson(MakeTimeDilationRecord(FilmedClient));
	}
	else
	{
		return MakeShared<FJsonValueNull>();
	}
}

TSharedPtr<FJsonValue> FPlayCheckBurstManager::MakeRunTimeDilationJson() const
{
	check(!bBackfillRun);
	if (!bTimeDilationObserved)
	{
		return MakeShared<FJsonValueNull>();
	}
	// The first filmed client is governed by the run's own slowed world, which found_at_begin, applied,
	// slowed_world and restore then describe. The observed range spans every filmed world, held_for_whole_run
	// holds only when every one held its expected value, and the tick count is the filming ticks on which any
	// one did not.
	FPlayCheckTimeDilationRecord RunRecord = MakeTimeDilationRecord(FilmedClients[0]);
	RunRecord.FilmedWorld.Reset();
	RunRecord.FilmingTicksOffExpected = FilmingTicksOffExpectedTimeDilation;
	for (int32 ClientIndex = 1; ClientIndex < FilmedClients.Num(); ++ClientIndex)
	{
		const FPlayCheckTimeDilationRecord ClientRecord = MakeTimeDilationRecord(FilmedClients[ClientIndex]);
		RunRecord.ObservedMin = FMath::Min(RunRecord.ObservedMin, ClientRecord.ObservedMin);
		RunRecord.ObservedMax = FMath::Max(RunRecord.ObservedMax, ClientRecord.ObservedMax);
		RunRecord.bHeldForWholeRun = RunRecord.bHeldForWholeRun && ClientRecord.bHeldForWholeRun;
	}
	return MakeTimeDilationRecordJson(RunRecord);
}

TArray<TSharedPtr<FJsonValue>> FPlayCheckBurstManager::MakeSlowedWorldsJson() const
{
	TArray<TSharedPtr<FJsonValue>> SlowedWorldsArray;
	if (!bTimeDilationSetByCapture)
	{
		return SlowedWorldsArray;
	}
	SlowedWorldsArray.Add(MakeShared<FJsonValueString>(SlowedWorldName));
	for (const FPlayCheckAdditionalSlowedWorld& SlowedWorld : AdditionalSlowedWorlds)
	{
		SlowedWorldsArray.Add(MakeShared<FJsonValueString>(SlowedWorld.WorldName));
	}
	return SlowedWorldsArray;
}

// The first of Filenames whose engine frame, by EngineFrameOf (unset for a frame with none), is FirstEngineFrame or later,
// and whether any of them has one at all.
template <typename EngineFrameFunctionType>
static const FString* FindFirstFrameFrom(const TArray<FString>& Filenames, const EngineFrameFunctionType& EngineFrameOf,
	const int64 FirstEngineFrame, bool& bOutAnyFrameTimed)
{
	const FString* FirstFrame = nullptr;
	int64 FirstFrameEngineFrame = TNumericLimits<int64>::Max();
	bOutAnyFrameTimed = false;
	for (const FString& Filename : Filenames)
	{
		const TOptional<int64> EngineFrame = EngineFrameOf(Filename);
		if (!EngineFrame.IsSet())
		{
			continue;
		}
		bOutAnyFrameTimed = true;
		if (EngineFrame.GetValue() >= FirstEngineFrame && EngineFrame.GetValue() < FirstFrameEngineFrame)
		{
			FirstFrame = &Filename;
			FirstFrameEngineFrame = EngineFrame.GetValue();
		}
	}
	return FirstFrame;
}

// A staged shot's subject, progress and budget, as shot_at_begin and each shots_ended entry carry them.
static void WriteShotProgressJson(FJsonObject& ShotObj, const FPlayCheckShotProgress& Progress)
{
	ShotObj.SetStringField(TEXT("subject_id"), Progress.SubjectId);
	ShotObj.SetNumberField(TEXT("shot_frames"), Progress.FramesElapsed);
	ShotObj.SetNumberField(TEXT("shot_world_seconds"), Progress.ElapsedWorldSeconds);
	ShotObj.SetNumberField(TEXT("budget_frames"), Progress.BudgetFrames);
	ShotObj.SetNumberField(TEXT("budget_world_seconds"), Progress.BudgetSeconds);
}

TArray<FPlayCheckBurstShotEnd> FPlayCheckBurstManager::PlaceShotsEnded(const FPlayCheckFilmedClient& FilmedClient, const bool bRealtime)
{
	TArray<FPlayCheckBurstShotEnd> ShotsEnded;
	for (const FPlayCheckBurstShotEnd& Recorded : FilmedClient.ShotsEnded)
	{
		const FPlayCheckShotEnd& ShotEnd = Recorded.End;
		// Every frame is placed by the engine frame it was drawn in, as the end is: a screenshot-path frame by its draw, and a
		// Realtime still by the frame it was rendered from, since its wall clock is its present, on a render thread a frame
		// behind. An end before its engine frame's camera update leaves that frame the first without the shot; any later end
		// leaves it showing the staged view, and the next frame is the first.
		const int64 FirstEngineFrameWithout = ShotEnd.EngineFrame + (ShotEnd.bEndedBeforeCameraUpdate ? 0 : 1);
		bool bAnyFrameTimed = false;
		const FString* FirstFrameAfter = nullptr;
		if (bRealtime)
		{
			FirstFrameAfter = FindFirstFrameFrom(FilmedClient.CapturedFrameFilenames, [&FilmedClient](const FString& Filename)
				{
					const int64* const EngineFrame = FilmedClient.RealtimeStillEngineFrameByFilename.Find(Filename);
					return EngineFrame != nullptr ? TOptional<int64>(*EngineFrame) : TOptional<int64>();
				}, FirstEngineFrameWithout, bAnyFrameTimed);
		}
		else
		{
			FirstFrameAfter = FindFirstFrameFrom(FilmedClient.CapturedFrameFilenames, [&FilmedClient](const FString& Filename)
				{
					const FPlayCheckFrameEngineClock* const EngineClock = FilmedClient.CapturedFrameEngineClockByFilename.Find(Filename);
					return EngineClock != nullptr && EngineClock->EngineFrame >= 0 ? TOptional<int64>(EngineClock->EngineFrame) : TOptional<int64>();
				}, FirstEngineFrameWithout, bAnyFrameTimed);
		}
		// A Realtime run's mp4 runs on between the stills it saves, up to the last frame it encoded.
		const bool bFilmedAfter = FirstFrameAfter != nullptr
			|| (bRealtime ? FirstEngineFrameWithout <= FilmedClient.RealtimeLastMp4EngineFrame : !bAnyFrameTimed);
		if (!bFilmedAfter)
		{
			continue;
		}
		FPlayCheckBurstShotEnd& Placed = ShotsEnded.AddDefaulted_GetRef();
		Placed.End = ShotEnd;
		// A pause that holds the camera keeps every frame until play resumes on the staged view, so none is named, neither a
		// still nor an mp4 frame. The mp4's frames are in present order, so their engine frames ascend, and an unknown one
		// (-1) never matches. An mp4 frame is named only as a line of the client's published index, and none when no later
		// mp4 frame has a known engine frame, usually because the mp4 ends before the shot does (a still after the mp4's
		// last frame can still show it).
		Placed.FirstFrameAfter = FirstFrameAfter != nullptr && !ShotEnd.bCameraHeldByPause ? *FirstFrameAfter : FString();
		if ((bRealtime || FilmedClient.bRecorderRows) && !ShotEnd.bCameraHeldByPause && !FilmedClient.Mp4FramesFilename.IsEmpty())
		{
			Placed.FirstMp4FrameAfter = FilmedClient.RealtimeMp4Frames.IndexOfByPredicate([FirstEngineFrameWithout](const FPlayCheckMp4Frame& Mp4Frame)
				{
					return Mp4Frame.EngineFrame >= FirstEngineFrameWithout;
				});
		}
	}
	return ShotsEnded;
}

TArray<FPlayCheckBurstShotEnd> FPlayCheckBurstManager::CollectShotsEnded(const FPlayCheckFilmedClient& FilmedClient) const
{
	// A backfill republishes the run as it was filmed: a Realtime run's still engine frames are not in its manifest to
	// place the ends again.
	return bBackfillRun ? FilmedClient.ShotsEnded : PlaceShotsEnded(FilmedClient, ActiveOptions.bRealtime);
}

void FPlayCheckBurstManager::WriteShotFields(FJsonObject& JsonObj, const FPlayCheckFilmedClient& FilmedClient) const
{
	if (FilmedClient.ShotAtBegin.IsSet())
	{
		const TSharedRef<FJsonObject> ShotAtBeginObj = MakeShared<FJsonObject>();
		WriteShotProgressJson(*ShotAtBeginObj, FilmedClient.ShotAtBegin.GetValue());
		JsonObj.SetObjectField(TEXT("shot_at_begin"), ShotAtBeginObj);
	}
	else
	{
		JsonObj.SetField(TEXT("shot_at_begin"), MakeShared<FJsonValueNull>());
	}

	TArray<TSharedPtr<FJsonValue>> ShotsEndedArray;
	for (const FPlayCheckBurstShotEnd& ShotEnd : CollectShotsEnded(FilmedClient))
	{
		const TSharedRef<FJsonObject> ShotEndObj = MakeShared<FJsonObject>();
		ShotEndObj->SetStringField(TEXT("reason"), ShotEnd.End.Reason);
		WriteShotProgressJson(*ShotEndObj, ShotEnd.End.Progress);
		ShotEndObj->SetNumberField(TEXT("engine_frame"), static_cast<double>(ShotEnd.End.EngineFrame));
		ShotEndObj->SetNumberField(TEXT("world_time_seconds"), ShotEnd.End.WorldTimeSeconds);
		ShotEndObj->SetNumberField(TEXT("wall_clock_time"), ShotEnd.End.WallClockSeconds);
		ShotEndObj->SetBoolField(TEXT("ended_before_camera_update"), ShotEnd.End.bEndedBeforeCameraUpdate);
		ShotEndObj->SetBoolField(TEXT("camera_held_by_pause"), ShotEnd.End.bCameraHeldByPause);
		if (ShotEnd.FirstFrameAfter.IsEmpty())
		{
			ShotEndObj->SetField(TEXT("first_frame_after"), MakeShared<FJsonValueNull>());
		}
		else
		{
			ShotEndObj->SetStringField(TEXT("first_frame_after"), ShotEnd.FirstFrameAfter);
		}
		if (ShotEnd.FirstMp4FrameAfter != INDEX_NONE)
		{
			ShotEndObj->SetNumberField(TEXT("first_mp4_frame_after"), ShotEnd.FirstMp4FrameAfter);
		}
		else
		{
			ShotEndObj->SetField(TEXT("first_mp4_frame_after"), MakeShared<FJsonValueNull>());
		}
		ShotsEndedArray.Add(MakeShared<FJsonValueObject>(ShotEndObj));
	}
	JsonObj.SetArrayField(TEXT("shots_ended"), ShotsEndedArray);
}

TOptional<FPlayCheckBurstManager::FSessionPlaySettingsRecord> FPlayCheckBurstManager::RecordSessionPlaySettings()
{
#if WITH_EDITOR
	if (GEditor == nullptr)
	{
		return TOptional<FSessionPlaySettingsRecord>();
	}
	// The session's own copy first: the editor duplicates the play settings into the request when play
	// starts, and a game may rewrite that copy (Lyra forces Standalone on its front-end maps), so the
	// copy is what ran. The editor's settings stand in when no session runs, as in an automation world.
	const TOptional<FPlayInEditorSessionInfo> SessionInfo = GEditor->GetPlayInEditorSessionInfo();
	const ULevelEditorPlaySettings* const PlaySettings = SessionInfo.IsSet() && SessionInfo->OriginalRequestParams.EditorPlaySettings != nullptr
		? SessionInfo->OriginalRequestParams.EditorPlaySettings.Get()
		: GetDefault<ULevelEditorPlaySettings>();
	check(PlaySettings);
	FSessionPlaySettingsRecord Record;
	EPlayNetMode PlayNetMode = PIE_Standalone;
	PlaySettings->GetPlayNetMode(PlayNetMode);
	Record.PlayNetMode = StaticEnum<EPlayNetMode>()->GetNameStringByValue(static_cast<int64>(PlayNetMode));
	const FLevelEditorPlayNetworkEmulationSettings& Emulation = PlaySettings->NetworkEmulationSettings;
	Record.bNetworkEmulationEnabled = Emulation.bIsNetworkEmulationEnabled;
	Record.NetworkEmulationProfile = Emulation.CurrentProfile;
	Record.NetworkEmulationTarget = StaticEnum<NetworkEmulationTarget>()->GetNameStringByValue(static_cast<int64>(Emulation.EmulationTarget));
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: play settings from %ls -- play_net_mode=%ls network_emulation enabled=%d profile='%ls' target=%ls",
		SessionInfo.IsSet() ? TEXT("the running session") : TEXT("the editor (no session running)"),
		*Record.PlayNetMode, Record.bNetworkEmulationEnabled ? 1 : 0, *Record.NetworkEmulationProfile, *Record.NetworkEmulationTarget);
	return Record;
#else
	return TOptional<FSessionPlaySettingsRecord>();
#endif
}

void FPlayCheckBurstManager::WriteSessionPlaySettingsFields(FJsonObject& JsonObj) const
{
	// The session's net mode and network emulation, so a reader knows that Fixed and Dilation timing
	// compress the emulated lag. Null outside the editor.
	if (SessionPlaySettingsAtBegin.IsSet())
	{
		JsonObj.SetStringField(TEXT("play_net_mode"), SessionPlaySettingsAtBegin->PlayNetMode);
		const TSharedRef<FJsonObject> EmulationObj = MakeShared<FJsonObject>();
		EmulationObj->SetBoolField(TEXT("enabled"), SessionPlaySettingsAtBegin->bNetworkEmulationEnabled);
		EmulationObj->SetStringField(TEXT("profile"), SessionPlaySettingsAtBegin->NetworkEmulationProfile);
		if (SessionPlaySettingsAtBegin->bNetworkEmulationEnabled)
		{
			EmulationObj->SetStringField(TEXT("target"), SessionPlaySettingsAtBegin->NetworkEmulationTarget);
		}
		else
		{
			EmulationObj->SetField(TEXT("target"), MakeShared<FJsonValueNull>());
		}
		JsonObj.SetObjectField(TEXT("network_emulation"), EmulationObj);
	}
	else
	{
		JsonObj.SetField(TEXT("play_net_mode"), MakeShared<FJsonValueNull>());
		JsonObj.SetField(TEXT("network_emulation"), MakeShared<FJsonValueNull>());
	}
}

void FPlayCheckBurstManager::WriteFilmedPlayerFields(FJsonObject& JsonObj, const FPlayCheckFilmedClient& FilmedClient) const
{
	// A manifest for one filmed player's frames; a run filming several also writes a multi_client manifest
	// above their folders.
	JsonObj.SetStringField(TEXT("manifest_kind"), TEXT("single_client"));

	// A backfill films nothing, so the record of who was filmed comes back from the manifest it reloaded,
	// and is null for one written before the record existed.
	if (bBackfillRun)
	{
		static const TCHAR* const PlayerFields[] = {
			TEXT("filmed_player"), TEXT("other_players"), TEXT("play_net_mode"), TEXT("network_emulation"), TEXT("frames_not_drawn"),
			TEXT("shot_at_begin"), TEXT("shots_ended"), TEXT("missing_frame_reasons"), TEXT("failure_cause"), TEXT("lighting_recipe_suppressed"),
		};
		for (const TCHAR* const Field : PlayerFields)
		{
			const TSharedPtr<FJsonValue> Reloaded = ReloadedManifestRoot.IsValid() ? ReloadedManifestRoot->TryGetField(Field) : nullptr;
			if (Reloaded.IsValid())
			{
				JsonObj.SetField(Field, Reloaded);
			}
			else
			{
				JsonObj.SetField(Field, MakeShared<FJsonValueNull>());
			}
		}
		return;
	}

	// The player this manifest's frames are of. Null for a run that began with no play world at all.
	if (FilmedClient.Player.Number == INDEX_NONE)
	{
		JsonObj.SetField(TEXT("filmed_player"), MakeShared<FJsonValueNull>());
	}
	else
	{
		JsonObj.SetObjectField(TEXT("filmed_player"), MakeFilmedPlayerJson(FilmedClient));
	}

	// Every player live at Begin that this manifest's frames are not of, so a reader sees there was a choice.
	JsonObj.SetArrayField(TEXT("other_players"),
		MakeOtherPlayersJson(CollectPlayersAtBeginExcept(MakeArrayView(&FilmedClient.Player.Number, 1))));

	WriteSessionPlaySettingsFields(JsonObj);

	JsonObj.SetNumberField(TEXT("frames_not_drawn"), FilmedClient.FramesNotDrawn);
	WriteShotFields(JsonObj, FilmedClient);
	// missing_frames by reason, why the player failed the run (null when it did not), and the lighting recipe's state.
	JsonObj.SetObjectField(TEXT("missing_frame_reasons"), MakeLostFrameReasonsJson(FilmedClient.LostFrameReasons));
	JsonObj.SetField(TEXT("failure_cause"), MakeStringOrNullJson(FilmedClient.FailureCause));
	JsonObj.SetBoolField(TEXT("lighting_recipe_suppressed"), bLightingRecipeSuppressedAtEnd);
}

bool FPlayCheckBurstManager::WriteManifestV2()
{
	// An aborted run writes its manifests without passing through ComposingSheets.
	if (!bBackfillRun)
	{
		TakeInputRecords();
	}

	// Realtime: this client's per-frame mp4 index, mp4_frames.jsonl, decided before anything is written, since the shot
	// fields' first_mp4_frame_after names a line of it and is null without one. Written only beside a published mp4_path,
	// which is set exactly when the status is "ok": a run aborted before ComposingSheets took up this client's mp4 carries
	// an "aborted:" status and writes none, while one aborted after keeps its "ok" mp4 and writes it. Realtime only, since a
	// Fixed or Dilation mp4 is encoded from the stills, whose rows already are its frames. A backfill keeps the name
	// Postprocess reloaded and never rewrites the sidecar.
	if (!bBackfillRun)
	{
		FPlayCheckFilmedClient& IndexClient = PipelineClient();
		ForgetUnwrittenMp4Stills(IndexClient);
		// Stills Sheets and None keep no frame PNG once the mp4 holds the footage; a run without one keeps them.
		IndexClient.bFramePngsDropped = ActiveOptions.Stills != EPlayCheckBurstStills::Auto && Mp4StatusDuringRun == TEXT("ok");
		IndexClient.Mp4FramesFilename.Reset();
		// A recorder run's mp4 is indexed too.
		if (UsesRecorders() && Mp4StatusDuringRun == TEXT("ok") && !IndexClient.RealtimeMp4Frames.IsEmpty())
		{
			const bool bIndexWithInput = ActiveManifestVersion >= FirstInputManifestVersion && ActiveOptions.bInputData;
			if (WritePlayCheckMp4FrameIndex(IndexClient, bIndexWithInput, IndexClient.OutputDirectory / PlayCheckMp4FramesFilename, ActiveRunToken))
			{
				IndexClient.Mp4FramesFilename = PlayCheckMp4FramesFilename;
			}
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"FPlayCheckBurstManager: token=%llu player %d's mp4_frames.jsonl could not be written -- its manifest publishes null for mp4_frames_path and every first_mp4_frame_after; the mp4 and stills stand",
					ActiveRunToken, IndexClient.Player.Number);
			}
		}
	}

	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	const TSharedRef<FJsonObject> JsonObj = MakeShared<FJsonObject>();
	// CurrentManifestVersion for anything this build films; see it for what each version means.
	// ActiveManifestVersion and not the constant, because a Postprocess() backfill republishes the
	// version of the rows it reloaded.
	JsonObj->SetNumberField(TEXT("manifest_version"), ActiveManifestVersion);
	JsonObj->SetStringField(TEXT("tag"), ActiveTag);
	JsonObj->SetStringField(TEXT("run_timestamp"), ActiveRunTimestamp);
	JsonObj->SetStringField(TEXT("label"), ActiveOptions.Label);
	// manifest v7: who these frames are of, what else was live, and the session they ran in.
	WriteFilmedPlayerFields(*JsonObj, FilmedClient);
	JsonObj->SetNumberField(TEXT("slomo_factor"), ActiveOptions.SlomoFactor);
	// slomo_factor is the REQUEST. What the world actually ran at is in time_dilation: a game can set its
	// own dilation during a run, the world can clamp the request, and a game's own dilation at Begin stands
	// when slomo is 1. Null for a realtime run, which observes nothing per frame, and for a backfill of a
	// manifest that predates the record. Read on this manifest's own filmed world.
	JsonObj->SetField(TEXT("time_dilation"), MakeTimeDilationJson(FilmedClient));
	// manifest v7: every world a Dilation run slowed, the authority first (time_dilation.slowed_world).
	// A backfill slows nothing and republishes the filmed run's list, null when it predates the key.
	if (bBackfillRun)
	{
		const TSharedPtr<FJsonValue> ReloadedSlowedWorlds = ReloadedManifestRoot.IsValid() ? ReloadedManifestRoot->TryGetField(TEXT("slowed_worlds")) : nullptr;
		if (ReloadedSlowedWorlds.IsValid())
		{
			JsonObj->SetField(TEXT("slowed_worlds"), ReloadedSlowedWorlds);
		}
		else
		{
			JsonObj->SetField(TEXT("slowed_worlds"), MakeShared<FJsonValueNull>());
		}
	}
	else
	{
		JsonObj->SetArrayField(TEXT("slowed_worlds"), MakeSlowedWorldsJson());
	}
	// Timing mode names the path that actually ran, so Postprocess/backfill and readers recover the
	// cadence: "fixed" => 1/fixed_fps per frame; "dilation" => slomo_factor; "realtime" => sampled
	// off the present hook at record_fps. The third value is not cosmetic -- a realtime run used to
	// report "dilation" here, which left the one field whose job is to name the path unable to
	// distinguish the two, and a reader had to infer it from every camera field in frame_timings[]
	// being a sentinel. Resolved at Begin() and restored by a backfill, never re-derived here from
	// options a backfill may not have been given -- asserted rather than defaulted, because a
	// silent re-derivation is exactly the bug this field's three values exist to remove.
	check(!ActiveTimingModeName.IsEmpty());
	JsonObj->SetStringField(TEXT("timing_mode"), ActiveTimingModeName);
	// How time advanced, in the two pacings a caller chooses between: fixed is world time at fixed_fps.
	JsonObj->SetStringField(TEXT("pacing"), ActiveTimingModeName == TEXT("fixed") ? TEXT("world_time") : TEXT("realtime"));
	JsonObj->SetNumberField(TEXT("fixed_fps"), FMath::Max(1, ActiveOptions.FixedFps));
	JsonObj->SetNumberField(TEXT("interval_render_frames"), ActiveOptions.IntervalRenderFrames);
	JsonObj->SetNumberField(TEXT("warmup_frames"), FMath::Max(0, ActiveOptions.WarmupFrames));
	// Only written when a settle ran while the run filmed. Each window flags the frame_timings[] rows rendered inside it
	// with "lighting_unsettled" (capture_start normally ends before frame 0); a settled row carries nothing.
	if (!LightingSettleWindows.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> SettleEvents;
		for (const FLightingSettleWindow& Window : LightingSettleWindows)
		{
			const TSharedRef<FJsonObject> EventObj = MakeShared<FJsonObject>();
			EventObj->SetStringField(TEXT("reason"), Window.Reason);
			EventObj->SetNumberField(TEXT("first_engine_frame"), static_cast<double>(Window.FirstEngineFrame));
			// null: filming ended while the settle still ran, so every later frame is under it.
			EventObj->SetField(TEXT("end_engine_frame"), Window.EndEngineFrame == MAX_int64
				? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>())
				: StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNumber>(static_cast<double>(Window.EndEngineFrame))));
			SettleEvents.Add(MakeShared<FJsonValueObject>(EventObj));
		}
		JsonObj->SetArrayField(TEXT("lighting_settle"), SettleEvents);
	}
	JsonObj->SetBoolField(TEXT("show_ui"), ActiveOptions.bShowUI);
	// The size the viewport was fixed at (null when none was), where the frames came from, and their size on disk.
	JsonObj->SetField(TEXT("resolution"), MakeSizeJson(PipelineClient().Resolution));
	JsonObj->SetField(TEXT("frame_source"), MakeStringOrNullJson(PipelineClient().FrameSource));
	JsonObj->SetField(TEXT("frame_size"), MakeSizeJson(PipelineClient().FrameSize));
	// The size the frames were captured at, which frame_size is too unless the frames were decoded from an mp4 the encoder
	// scaled down. Null when no frame was captured as pixels: a Realtime run that sampled no still.
	if (!bBackfillRun && !ActiveOptions.bRealtime && PipelineClient().CaptureFrameSize == FIntPoint::ZeroValue)
	{
		PipelineClient().CaptureFrameSize = PipelineClient().FrameSize;
	}
	JsonObj->SetField(TEXT("capture_frame_size"), MakeSizeJson(PipelineClient().CaptureFrameSize));
	JsonObj->SetBoolField(TEXT("timecode"), ActiveOptions.bTimecode);
	// Whether the frames on disk carry the stamp, which a run that asked for one can still lack: one whose
	// compose failed, or that was aborted, never reached the stamp pass. A backfill keeps the filmed
	// answer. A manifest from before this field says only that the stamp was asked for; a live run
	// measures frame_difference_mean_abs in the compose that precedes its stamp, so such a run that
	// published no measured value at all never reached the stamp either.
	bool bFramesStamped = !bBackfillRun && StampedCount > 0;
	if (bBackfillRun && ReloadedManifestRoot.IsValid() && !ReloadedManifestRoot->TryGetBoolField(TEXT("frames_stamped"), bFramesStamped))
	{
		bool bStampRequested = false;
		bool bFilmedDifferenceMeasured = false;
		const TArray<TSharedPtr<FJsonValue>>* FilmedTimings = nullptr;
		if (ReloadedManifestRoot->TryGetBoolField(TEXT("timecode"), bStampRequested) && bStampRequested
			&& ReloadedManifestRoot->TryGetArrayField(TEXT("frame_timings"), FilmedTimings))
		{
			for (const TSharedPtr<FJsonValue>& FilmedTiming : *FilmedTimings)
			{
				const TSharedPtr<FJsonObject>* FilmedTimingObject = nullptr;
				double FilmedDifference = 0.0;
				if (FilmedTiming.IsValid() && FilmedTiming->TryGetObject(FilmedTimingObject)
					&& (*FilmedTimingObject)->TryGetNumberField(TEXT("frame_difference_mean_abs"), FilmedDifference))
				{
					bFilmedDifferenceMeasured = true;
					break;
				}
			}
		}
		bFramesStamped = bStampRequested && bFilmedDifferenceMeasured;
	}
	JsonObj->SetBoolField(TEXT("frames_stamped"), bFramesStamped);
	JsonObj->SetNumberField(TEXT("timecode_scale"), ActiveOptions.TimecodeScale);
	// The PIXEL half of the camera record, recorded beside the timecode flags it shares its stamp
	// pass with. Without it a run whose frames carry no LENS/ROT/SUBJ lines is indistinguishable
	// from a run whose stamp pass failed -- and the option's whole point is that the manifest keeps
	// the record when the pixels do not.
	JsonObj->SetBoolField(TEXT("camera_telemetry"), ActiveOptions.bCameraTelemetry);
	// manifest v8: what PlayCheck injected into this manifest's player over the capture window. A backfill writes
	// null here and republishes the filmed object with the other filming fields below.
	const bool bWriteInputFields = ActiveManifestVersion >= FirstInputManifestVersion;
	if (bWriteInputFields)
	{
		JsonObj->SetBoolField(TEXT("input_data"), ActiveOptions.bInputData);
		JsonObj->SetBoolField(TEXT("input_burn_in"), ActiveOptions.bInputBurnIn);
		// What happened to the burn-in; a run that ended before this client's burn-in stage decided was aborted out of it.
		if (bBackfillRun)
		{
			JsonObj->SetField(TEXT("input_burn_in_status"), MakeShared<FJsonValueNull>());
		}
		else
		{
			const FString InputBurnInStatus = !FilmedClient.InputBurnInStatus.IsEmpty() ? FilmedClient.InputBurnInStatus
				: !ActiveOptions.bInputBurnIn ? FString(TEXT("skipped:off"))
				: ActiveOptions.bRealtime ? FString(TEXT("skipped:realtime"))
				: FString(TEXT("skipped:aborted"));
			JsonObj->SetStringField(TEXT("input_burn_in_status"), InputBurnInStatus);
		}
		if (ActiveOptions.bInputData && !bBackfillRun)
		{
			JsonObj->SetObjectField(TEXT("input"), UE::PlayCheck::MakeInputManifestJson(FilmedClient.InputRecord, InputWindowFirstEngineFrame, InputWindowLastEngineFrame));
		}
		else
		{
			JsonObj->SetField(TEXT("input"), MakeShared<FJsonValueNull>());
		}
	}
	JsonObj->SetNumberField(TEXT("requested_frames"), RequestedFrameCount);
	JsonObj->SetNumberField(TEXT("delivered_frames"), FilmedClient.DeliveredFrameCount);

	// playback_fps fields
	if (ResolvedPlaybackFpsRequested > 0)
	{
		JsonObj->SetNumberField(TEXT("playback_fps_requested"), ResolvedPlaybackFpsRequested);
	}
	else
	{
		JsonObj->SetField(TEXT("playback_fps_requested"), MakeShared<FJsonValueNull>());
	}
	JsonObj->SetNumberField(TEXT("playback_fps_used"), ResolvedPlaybackFpsUsed);

	// Normalize to absolute.
	const FString AbsoluteOutputDir = FPaths::ConvertRelativePathToFull(FilmedClient.OutputDirectory);
	JsonObj->SetStringField(TEXT("output_directory"), AbsoluteOutputDir);
	JsonObj->SetStringField(TEXT("audio_capture"), TEXT("not_implemented"));

	// contact_sheets[]
	//
	// frame_first and frame_last are INDICES INTO THE SORTED frames[] ARRAY, not frame_NNNN
	// numbers -- the same coordinate system overview_sheet below uses, and the two coincide today
	// only because BuildFrameFilename zero-pads from 0000.
	//
	// Every entry carries frame_stride and coverage, dense sheets included, under this writer's
	// own rule that a reader must be able to tell "this path records no such thing" from "this key
	// is missing". 1 is a legal truthful stride, so no sentinel is needed and no key is dropped.
	// The two exist so that BOTH kinds of sheet in this manifest describe their coverage the same
	// way: a reader that greps coverage is right without arithmetic, and the dense marker is
	// deliberately a different word from the overview's.
	//
	// tile_count is READ from what the composer actually laid down, and is no longer
	// frame_last - frame_first + 1. That derivation is true of a contiguous sheet and of nothing
	// else, so it is wrong by a factor of the stride for anything that strides -- and the value is
	// identical on every dense sheet, which is why removing the derivation changes no reader's
	// behaviour and does not move manifest_version.
	TArray<TSharedPtr<FJsonValue>> SheetsArray;
	for (int32 SheetIndex = 0; SheetIndex < ComposedSheetFilenames.Num(); ++SheetIndex)
	{
		const TSharedRef<FJsonObject> SheetObj = MakeShared<FJsonObject>();
		SheetObj->SetStringField(TEXT("path"), ComposedSheetFilenames[SheetIndex]);
		SheetObj->SetStringField(TEXT("coverage"), TEXT("contiguous"));
		SheetObj->SetNumberField(TEXT("frame_stride"), 1);
		SheetObj->SetNumberField(TEXT("frame_first"), ComposedSheetFrameFirsts[SheetIndex]);
		SheetObj->SetNumberField(TEXT("frame_last"), ComposedSheetFrameLasts[SheetIndex]);
		SheetObj->SetNumberField(TEXT("tile_count"), ComposedSheetTileCounts[SheetIndex]);
		SheetsArray.Add(MakeShared<FJsonValueObject>(SheetObj));
	}
	JsonObj->SetArrayField(TEXT("contact_sheets"), SheetsArray);

	// tile_size, sheet_grid
	const TSharedRef<FJsonObject> TileSizeObj = MakeShared<FJsonObject>();
	TileSizeObj->SetNumberField(TEXT("width"), ActiveOptions.TileWidth);
	TileSizeObj->SetNumberField(TEXT("height"), ActiveOptions.TileHeight);
	JsonObj->SetObjectField(TEXT("tile_size"), TileSizeObj);

	const TSharedRef<FJsonObject> SheetGridObj = MakeShared<FJsonObject>();
	SheetGridObj->SetNumberField(TEXT("cols"), ActiveOptions.SheetGridCols);
	SheetGridObj->SetNumberField(TEXT("rows"), ActiveOptions.SheetGridRows);
	JsonObj->SetObjectField(TEXT("sheet_grid"), SheetGridObj);

	// overview_sheet: the run's root node, a TOP-LEVEL key and deliberately NOT a
	// contact_sheets[] entry -- see the overview pass in ComposeContactSheetsNative for the two
	// downstream consumers that read that array without discriminating one kind of sheet from
	// another. A reader that ignores this key gets exactly what it got before it existed, which
	// is why manifest_version does not move: no existing key changes name, type, meaning or
	// attribution.
	//
	// frame_first, frame_last and frame_indices are INDICES INTO THE SORTED frames[] ARRAY, not
	// frame_NNNN numbers. The two coincide today only because BuildFrameFilename zero-pads from 0000
	// and warmup_frames discards before the counter starts.
	if (ComposedOverviewSheetFilename.IsEmpty())
	{
		// null, which is the form this manifest already uses for absence (mp4_path,
		// mp4_error, playback_fps_requested). A reader must be able to tell "this run has
		// no overview" from "this build does not write one", and an omitted key says neither.
		JsonObj->SetField(TEXT("overview_sheet"), MakeShared<FJsonValueNull>());
	}
	else
	{
		const TSharedRef<FJsonObject> OverviewObj = MakeShared<FJsonObject>();
		OverviewObj->SetStringField(TEXT("path"), ComposedOverviewSheetFilename);
		OverviewObj->SetStringField(TEXT("coverage"), TEXT("strided"));
		OverviewObj->SetNumberField(TEXT("frame_stride"), ComposedOverviewStride);
		// The REAL stored count, never last-first+1: that derivation is only true of a contiguous
		// sheet, and this one is the sheet it is not true of.
		OverviewObj->SetNumberField(TEXT("tile_count"), ComposedOverviewFrameIndices.Num());
		OverviewObj->SetNumberField(TEXT("frame_first"), ComposedOverviewFrameIndices[0]);
		OverviewObj->SetNumberField(TEXT("frame_last"), ComposedOverviewFrameIndices.Last());

		TArray<TSharedPtr<FJsonValue>> OverviewFrameIndicesArray;
		OverviewFrameIndicesArray.Reserve(ComposedOverviewFrameIndices.Num());
		for (const int32 OverviewFrameIndex : ComposedOverviewFrameIndices)
		{
			OverviewFrameIndicesArray.Add(MakeShared<FJsonValueNumber>(OverviewFrameIndex));
		}
		OverviewObj->SetArrayField(TEXT("frame_indices"), OverviewFrameIndicesArray);

		// The overview's OWN geometry. A reader slicing its tiles must not inherit the dense
		// sheets' tile_size and sheet_grid above, which describe a different image at a different
		// tile height and would slice this one into nonsense.
		const TSharedRef<FJsonObject> OverviewTileSizeObj = MakeShared<FJsonObject>();
		OverviewTileSizeObj->SetNumberField(TEXT("width"), ComposedOverviewTileWidth);
		OverviewTileSizeObj->SetNumberField(TEXT("height"), ComposedOverviewTileHeight);
		OverviewObj->SetObjectField(TEXT("tile_size"), OverviewTileSizeObj);

		const TSharedRef<FJsonObject> OverviewGridObj = MakeShared<FJsonObject>();
		OverviewGridObj->SetNumberField(TEXT("cols"), ComposedOverviewGridCols);
		OverviewGridObj->SetNumberField(TEXT("rows"), ComposedOverviewGridRows);
		OverviewObj->SetObjectField(TEXT("sheet_grid"), OverviewGridObj);

		JsonObj->SetObjectField(TEXT("overview_sheet"), OverviewObj);
	}

	// mp4 block
	if (Mp4StatusDuringRun == TEXT("ok"))
	{
		JsonObj->SetStringField(TEXT("mp4_path"), FString::Printf(TEXT("%s.mp4"), *ActiveTag));
	}
	else
	{
		JsonObj->SetField(TEXT("mp4_path"), MakeShared<FJsonValueNull>());
	}
	JsonObj->SetStringField(TEXT("mp4_status"), Mp4StatusDuringRun);
	JsonObj->SetField(TEXT("mp4_size"), Mp4StatusDuringRun == TEXT("ok") ? MakeSizeJson(PipelineClient().Mp4Size) : MakeSizeJson({}));

	// Why the encode failed, in the encoder's or the frame reader's own words; null for every other
	// status, including the skips and aborts, whose status string already says why.
	if (Mp4StatusDuringRun == TEXT("failed"))
	{
		JsonObj->SetStringField(TEXT("mp4_error"), Mp4ErrorDuringRun);
	}
	else
	{
		JsonObj->SetField(TEXT("mp4_error"), MakeShared<FJsonValueNull>());
	}
	// What an "ok" mp4 is missing -- Realtime frames skipped while the filmed region was another size; null when it is whole.
	if (Mp4StatusDuringRun == TEXT("ok") && !Mp4NoteDuringRun.IsEmpty())
	{
		JsonObj->SetStringField(TEXT("mp4_note"), Mp4NoteDuringRun);
	}
	else
	{
		JsonObj->SetField(TEXT("mp4_note"), MakeShared<FJsonValueNull>());
	}

	// Codec used.
	const FString CodecStr = ResolveMp4CodecLabel();
	JsonObj->SetStringField(TEXT("mp4_codec_used"), CodecStr);

	// The GOP length this run's encoder was actually given, so a reader can pick a seek
	// granularity without probing the file. A number ONLY when this run's mp4 was written by the
	// in-process H.264 encode on the screenshot path; JSON null covers a run that wrote no mp4 at
	// all and the realtime path.
	//
	// The realtime path publishes the absence form rather than a number of its own on purpose. Its
	// recorder forces a keyframe on the first encoded frame, after any skipped frame and about once a
	// second of wall clock. A number in this key on that path would be a different unit wearing the
	// same name. A Realtime run's mp4_frames.jsonl marks each keyframe instead.
	const bool bKeyframeIntervalIsInSourceFrames =
		Mp4CodecLabelOverride.IsEmpty()
		&& bMp4EncodeAttempted
		&& Mp4StatusDuringRun == TEXT("ok");
	// A backfill that kept the filmed mp4 republishes the interval it was filmed with (null for a Realtime run's).
	const TSharedPtr<FJsonValue> FilmedKeyframeInterval = bBackfillRun && !Mp4CodecLabelOverride.IsEmpty() && ReloadedManifestRoot.IsValid()
		? ReloadedManifestRoot->TryGetField(TEXT("mp4_keyframe_interval_frames"))
		: nullptr;
	if (bKeyframeIntervalIsInSourceFrames)
	{
		JsonObj->SetNumberField(TEXT("mp4_keyframe_interval_frames"),
			PlayCheckMp4KeyframeIntervalFrames);
	}
	else if (FilmedKeyframeInterval.IsValid())
	{
		JsonObj->SetField(TEXT("mp4_keyframe_interval_frames"), FilmedKeyframeInterval);
	}
	else
	{
		JsonObj->SetField(TEXT("mp4_keyframe_interval_frames"), MakeShared<FJsonValueNull>());
	}

	// Realtime: the wall clock of this client's mp4's first sample (FPlayCheckRealtimeRecorder::GetFirstEncodedFrameWallClock).
	// Null on the screenshot paths and when no frame was encoded; a backfill republishes the filmed value.
	const TSharedPtr<FJsonValue> ReloadedFirstFrameWallClock = bBackfillRun && ReloadedManifestRoot.IsValid()
		? ReloadedManifestRoot->TryGetField(TEXT("realtime_first_frame_wall_clock"))
		: nullptr;
	if (ReloadedFirstFrameWallClock.IsValid())
	{
		JsonObj->SetField(TEXT("realtime_first_frame_wall_clock"), ReloadedFirstFrameWallClock);
	}
	else if (FilmedClient.RealtimeFirstFrameWallClock >= 0.0)
	{
		JsonObj->SetNumberField(TEXT("realtime_first_frame_wall_clock"), FilmedClient.RealtimeFirstFrameWallClock);
	}
	else
	{
		JsonObj->SetField(TEXT("realtime_first_frame_wall_clock"), MakeShared<FJsonValueNull>());
	}

	// Realtime: the frames a second this client's mp4 actually averaged. Well below the run's record_fps, the editor could
	// not render faster (a GPU shared with other editors) and short events can fall between frames. Null on the screenshot
	// paths and for an mp4 that did not come out; a backfill republishes the filmed value.
	const TSharedPtr<FJsonValue> ReloadedDeliveredFps = bBackfillRun && ReloadedManifestRoot.IsValid()
		? ReloadedManifestRoot->TryGetField(TEXT("realtime_delivered_fps"))
		: nullptr;
	if (ReloadedDeliveredFps.IsValid())
	{
		JsonObj->SetField(TEXT("realtime_delivered_fps"), ReloadedDeliveredFps);
	}
	else if (FilmedClient.RealtimeDeliveredFps >= 0.0)
	{
		JsonObj->SetNumberField(TEXT("realtime_delivered_fps"), FMath::RoundToDouble(FilmedClient.RealtimeDeliveredFps * 10.0) / 10.0);
	}
	else
	{
		JsonObj->SetField(TEXT("realtime_delivered_fps"), MakeShared<FJsonValueNull>());
	}

	// Realtime: frames sent to this client's encoder that its mp4 lacks (refused, dropped while the encoder's frames in
	// flight were full, or never returned), and frames encoded though their copy into the encoder's texture was not seen
	// complete in time, each of which may show part of an earlier frame. A few are no harm to most recordings; whoever
	// judges the mp4 decides. Null on the screenshot paths and when no encoder opened; a backfill republishes the filmed
	// values. realtime_dropped_stills: stills dropped before being named. capture_readback_* (Fixed and Dilation only): frames
	// that waited for a readback slot, the longest wait, and frames dropped (listed in missing_frames). A backfill republishes
	// each as filmed, null when the reloaded manifest has none.
	const TPair<const TCHAR*, int32> EncoderCounts[] = {
		{ TEXT("realtime_encoder_dropped_frames"), FilmedClient.RealtimeEncoderDroppedFrames },
		{ TEXT("realtime_encoder_fence_timeouts"), FilmedClient.RealtimeEncoderFenceTimeouts },
		{ TEXT("realtime_dropped_stills"), FilmedClient.RealtimeDroppedStills },
		{ TEXT("capture_readback_waits"), ActiveOptions.bRealtime ? -1 : FilmedClient.ReadbackWaits },
		{ TEXT("capture_readback_longest_wait_ms"), ActiveOptions.bRealtime ? -1 : FMath::CeilToInt(FilmedClient.ReadbackWaitSecondsMax * 1000.0) },
		{ TEXT("capture_readback_dropped"), ActiveOptions.bRealtime ? -1 : FilmedClient.ReadbackDropped },
	};
	for (const TPair<const TCHAR*, int32>& EncoderCount : EncoderCounts)
	{
		const TSharedPtr<FJsonValue> ReloadedCount = bBackfillRun && ReloadedManifestRoot.IsValid()
			? ReloadedManifestRoot->TryGetField(EncoderCount.Key)
			: nullptr;
		if (ReloadedCount.IsValid())
		{
			JsonObj->SetField(EncoderCount.Key, ReloadedCount);
		}
		else if (EncoderCount.Value >= 0 && !bBackfillRun)
		{
			JsonObj->SetNumberField(EncoderCount.Key, EncoderCount.Value);
		}
		else
		{
			JsonObj->SetField(EncoderCount.Key, MakeShared<FJsonValueNull>());
		}
	}

	// A recorder run alone (capture.GpuRecorder) writes these, so a run without it keeps the keys it had. gpu_recorder: the
	// mp4 was encoded as the frames were drawn, and the rows are its frames. capture_encoder_*: frames that waited for the
	// encoder to take an earlier one, and the longest wait. A backfill republishes them as filmed (FilmingFields).
	if (FilmedClient.bRecorderRows)
	{
		JsonObj->SetBoolField(TEXT("gpu_recorder"), true);
		JsonObj->SetNumberField(TEXT("capture_encoder_waits"), FilmedClient.RecorderEncoderWaits);
		JsonObj->SetNumberField(TEXT("capture_encoder_longest_wait_ms"), FMath::CeilToInt(FilmedClient.RecorderEncoderWaitSecondsMax * 1000.0));
	}

	// Realtime: the per-frame index of this client's published mp4, mp4_frames.jsonl beside this manifest, as decided at
	// the top of this writer, and how many lines it holds. A sidecar rather than manifest rows: a 60 s run adds about 1800
	// lines per client, and the manifest is read whole. A backfill republishes both keys as filmed, unless Postprocess
	// refused the name.
	if (!FilmedClient.Mp4FramesFilename.IsEmpty())
	{
		JsonObj->SetStringField(TEXT("mp4_frames_path"), FilmedClient.Mp4FramesFilename);
		if (bBackfillRun)
		{
			const TSharedPtr<FJsonValue> ReloadedMp4FrameCount = ReloadedManifestRoot.IsValid()
				? ReloadedManifestRoot->TryGetField(TEXT("mp4_frame_count"))
				: nullptr;
			JsonObj->SetField(TEXT("mp4_frame_count"),
				ReloadedMp4FrameCount.IsValid() ? ReloadedMp4FrameCount : TSharedPtr<FJsonValue>(MakeShared<FJsonValueNull>()));
		}
		else
		{
			JsonObj->SetNumberField(TEXT("mp4_frame_count"), FilmedClient.RealtimeMp4Frames.Num());
		}
	}
	else
	{
		JsonObj->SetField(TEXT("mp4_frames_path"), MakeShared<FJsonValueNull>());
		JsonObj->SetField(TEXT("mp4_frame_count"), MakeShared<FJsonValueNull>());
	}

	// stills: the capture's option; a backfill republishes the filmed one, "auto" when its manifest predates it.
	// stills_pixels: "mp4" when frames[] and the sheets hold pixels decoded from the mp4, on this pass or the one a
	// backfill reloads, else "capture".
	FString FilmedStills = GetPlayCheckStillsName(ActiveOptions.Stills);
	FString FilmedStillsPixels;
	if (bBackfillRun)
	{
		FilmedStills = GetPlayCheckStillsName(EPlayCheckBurstStills::Auto);
		if (ReloadedManifestRoot.IsValid())
		{
			ReloadedManifestRoot->TryGetStringField(TEXT("stills"), FilmedStills);
			ReloadedManifestRoot->TryGetStringField(TEXT("stills_pixels"), FilmedStillsPixels);
		}
	}
	JsonObj->SetStringField(TEXT("stills"), FilmedStills);

	// frames[] (sorted): the frame PNGs on disk, so none when they are dropped; the rows below keep every frame.
	TArray<FString> SortedFilenames = FilmedClient.CapturedFrameFilenames;
	SortCaptureFrameFilenames(SortedFilenames);
	TArray<TSharedPtr<FJsonValue>> FramesArray;
	if (!FilmedClient.bFramePngsDropped)
	{
		for (const FString& Filename : SortedFilenames)
		{
			// A recorder run's PNGs are the stills it kept; its other rows' frames are in the mp4 alone.
			if (!FilmedClient.bRecorderRows || FilmedClient.RecorderStillFilenames.Contains(Filename))
			{
				FramesArray.Add(MakeShared<FJsonValueString>(Filename));
			}
		}
	}
	JsonObj->SetArrayField(TEXT("frames"), FramesArray);
	// Null when this manifest publishes no frame and no sheet, so there are no pixels to place.
	if (FramesArray.IsEmpty() && ComposedSheetFilenames.IsEmpty() && ComposedOverviewSheetFilename.IsEmpty())
	{
		JsonObj->SetField(TEXT("stills_pixels"), MakeShared<FJsonValueNull>());
	}
	else
	{
		// A recorder run's stills are read back as drawn, and its sheets, the only pixels left without one, are the mp4's.
		const bool bRecorderSheetsAlone = FilmedClient.bRecorderRows && FramesArray.IsEmpty();
		JsonObj->SetStringField(TEXT("stills_pixels"),
			FilmedClient.bStillsFromMp4 || FilmedStillsPixels == TEXT("mp4") || bRecorderSheetsAlone ? TEXT("mp4") : TEXT("capture"));
	}

	// mp4_frame per row. A Fixed or Dilation mp4 is encoded from the delivered frames in this order, so a row's place is
	// its mp4 frame. A Realtime row is the mp4 frame its still was written from, else the first one showing its engine
	// frame. A backfill republishes what its rows carry.
	// A recorder run's row names its mp4 frame by the engine frame both show, as a Realtime row does.
	const bool bRowsAreMp4Frames = ActiveTimingModeName != TEXT("realtime") && Mp4StatusDuringRun == TEXT("ok") && ResolveMp4CodecLabel() == TEXT("h264_mf")
		&& !FilmedClient.bRecorderRows;
	TMap<FString, int32> Mp4FrameByFilename;
	const TArray<TSharedPtr<FJsonValue>>* FilmedRows = nullptr;
	if (bBackfillRun && ReloadedManifestRoot.IsValid() && ReloadedManifestRoot->TryGetArrayField(TEXT("frame_timings"), FilmedRows))
	{
		for (const TSharedPtr<FJsonValue>& FilmedRow : *FilmedRows)
		{
			const TSharedPtr<FJsonObject>* FilmedRowObject = nullptr;
			FString FilmedFilename;
			int32 FilmedMp4Frame = INDEX_NONE;
			if (FilmedRow.IsValid() && FilmedRow->TryGetObject(FilmedRowObject) && (*FilmedRowObject)->TryGetStringField(TEXT("file"), FilmedFilename)
				&& (*FilmedRowObject)->TryGetNumberField(TEXT("mp4_frame"), FilmedMp4Frame) && FilmedMp4Frame >= 0)
			{
				Mp4FrameByFilename.Add(FilmedFilename, FilmedMp4Frame);
			}
		}
	}
	else if (!bBackfillRun)
	{
		TMap<int64, int32> Mp4FrameByEngineFrame;
		for (int32 Mp4FrameIndex = 0; Mp4FrameIndex < FilmedClient.RealtimeMp4Frames.Num(); ++Mp4FrameIndex)
		{
			const int64 EngineFrame = FilmedClient.RealtimeMp4Frames[Mp4FrameIndex].EngineFrame;
			if (EngineFrame >= 0 && !Mp4FrameByEngineFrame.Contains(EngineFrame))
			{
				Mp4FrameByEngineFrame.Add(EngineFrame, Mp4FrameIndex);
			}
		}
		for (const TPair<FString, int64>& StillEngineFrame : FilmedClient.RealtimeStillEngineFrameByFilename)
		{
			if (const int32* const Mp4FrameIndex = Mp4FrameByEngineFrame.Find(StillEngineFrame.Value))
			{
				Mp4FrameByFilename.Add(StillEngineFrame.Key, *Mp4FrameIndex);
			}
		}
		for (const FPlayCheckMp4Still& Still : FilmedClient.Mp4Stills)
		{
			Mp4FrameByFilename.Add(Still.Filename, Still.Mp4Frame);
		}
	}

	// Requested and not written: absent from frames[] and the sheets, and from the mp4 unless it was to be written from it.
	TArray<TSharedPtr<FJsonValue>> MissingFramesArray;
	for (const FString& Filename : FilmedClient.MissingFrameFilenames)
	{
		MissingFramesArray.Add(MakeShared<FJsonValueString>(Filename));
	}
	JsonObj->SetArrayField(TEXT("missing_frames"), MissingFramesArray);

	// frame_timings[] (added in manifest v3, re-attributed in v4) -- a SIBLING of frames[], in the
	// same sorted order, never a restructuring of it: ParseManifestForPostprocess above and the
	// external tile checker both read frames[] as bare strings. Each entry carries the world clock
	// read on the DRAW that produced that frame's pixels, so a contact-sheet tile index and a trace
	// row name the same instant.
	TArray<TSharedPtr<FJsonValue>> FrameTimingsArray;
	int32 FramesWithClock = 0;
	// The camera's per-captured-frame step is derived HERE, from absolute values carried across
	// iterations of this sorted loop, exactly as the stamping pass derives its world and wall
	// deltas. Deriving it at request time instead would put it in REQUEST order while this loop
	// walks SORTED order, and any path that reassigns CapturedFrameFilenames would silently attribute
	// each delta to the wrong frame.
	FPlayCheckCameraStep CameraStep;
	int32 FramesWithCamera = 0;
	int32 FramesWithSubject = 0;
	int32 FramesWithDifference = 0;
	// A backfill re-measures the difference from frames that already carry the live run's stamp, so its
	// own column would count the stamp's changing digits. A stamped run's filmed values, taken from the
	// clean frames before the stamp landed, are republished instead -- unless the filmed rows were in
	// another order (a run past frame 9999 from before the frames were sorted by number), where each value
	// measured a different predecessor and none is republished.
	const bool bFilmedFramesStamped = bBackfillRun && bFramesStamped;
	TMap<FString, TSharedPtr<FJsonValue>> FilmedFrameDifferences;
	if (bFilmedFramesStamped)
	{
		TArray<FString> FilmedFrameOrder;
		const TArray<TSharedPtr<FJsonValue>>* FilmedFrames = nullptr;
		if (ReloadedManifestRoot->TryGetArrayField(TEXT("frames"), FilmedFrames))
		{
			for (const TSharedPtr<FJsonValue>& FilmedFrame : *FilmedFrames)
			{
				FString FilmedFrameName;
				if (FilmedFrame.IsValid())
				{
					FilmedFrame->TryGetString(FilmedFrameName);
				}
				FilmedFrameOrder.Add(FilmedFrameName);
			}
		}
		TArray<FString> SortedFilmedFrameOrder = FilmedFrameOrder;
		SortCaptureFrameFilenames(SortedFilmedFrameOrder);
		const TArray<TSharedPtr<FJsonValue>>* FilmedTimings = nullptr;
		if (SortedFilmedFrameOrder == FilmedFrameOrder && ReloadedManifestRoot->TryGetArrayField(TEXT("frame_timings"), FilmedTimings))
		{
			for (const TSharedPtr<FJsonValue>& FilmedTiming : *FilmedTimings)
			{
				const TSharedPtr<FJsonObject>* FilmedTimingObject = nullptr;
				FString FilmedFilename;
				if (FilmedTiming.IsValid() && FilmedTiming->TryGetObject(FilmedTimingObject)
					&& (*FilmedTimingObject)->TryGetStringField(TEXT("file"), FilmedFilename))
				{
					FilmedFrameDifferences.Add(FilmedFilename, (*FilmedTimingObject)->TryGetField(TEXT("frame_difference_mean_abs")));
				}
			}
		}
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: backfill of a stamped run -- frame_difference_mean_abs keeps the %d values filmed from its clean frames rather than measuring its stamped ones%ls",
			FilmedFrameDifferences.Num(),
			SortedFilmedFrameOrder == FilmedFrameOrder ? TEXT("") : TEXT(" (none: its rows were filmed in another order, so each measured a different predecessor)"));
	}

	// manifest v8's per-row input keys. A live run derives them once per client from its input record and its rows'
	// engine frames; Realtime rows, input_data off and rows with no engine clock carry null. A backfill never reads
	// the recorder: it republishes each reloaded row's three keys verbatim, by filename.
	const FPlayCheckInputFrames* InputFrames = nullptr;
	if (bWriteInputFields && !bBackfillRun && ActiveOptions.bInputData && !ActiveOptions.bRealtime)
	{
		FPlayCheckFilmedClient& InputClient = PipelineClient();
		if (!InputClient.InputFrames.IsSet() || InputClient.InputFrames->Frames.Num() != SortedFilenames.Num())
		{
			TArray<int64> SavedEngineFrames;
			SavedEngineFrames.Reserve(SortedFilenames.Num());
			for (const FString& Filename : SortedFilenames)
			{
				const FPlayCheckFrameEngineClock* const EngineClock = InputClient.CapturedFrameEngineClockByFilename.Find(Filename);
				SavedEngineFrames.Add(EngineClock != nullptr && EngineClock->EngineFrame >= 0 ? EngineClock->EngineFrame : INDEX_NONE);
			}
			// The rows carry no after-effect, so none is derived.
			InputClient.InputFrames = UE::PlayCheck::DeriveInputFrames(InputClient.InputRecord, SavedEngineFrames, 0);
		}
		InputFrames = &InputClient.InputFrames.GetValue();
	}
	TMap<FString, TSharedPtr<FJsonObject>> FilmedInputRows;
	// A backfill republishes the filmed rows' input fields and lighting_unsettled flags.
	if ((bWriteInputFields || !LightingSettleWindows.IsEmpty()) && bBackfillRun && ReloadedManifestRoot.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* FilmedTimings = nullptr;
		if (ReloadedManifestRoot->TryGetArrayField(TEXT("frame_timings"), FilmedTimings))
		{
			for (const TSharedPtr<FJsonValue>& FilmedTiming : *FilmedTimings)
			{
				const TSharedPtr<FJsonObject>* FilmedTimingObject = nullptr;
				FString FilmedFilename;
				if (FilmedTiming.IsValid() && FilmedTiming->TryGetObject(FilmedTimingObject)
					&& (*FilmedTimingObject)->TryGetStringField(TEXT("file"), FilmedFilename))
				{
					FilmedInputRows.Add(FilmedFilename, *FilmedTimingObject);
				}
			}
		}
	}
	int32 RowsWithInputState = 0;
	int32 RowsWithHeldInput = 0;
	int32 RowIndex = -1;
	for (const FString& Filename : SortedFilenames)
	{
		++RowIndex;
		const TPair<double, int32>* const Timing = FilmedClient.CapturedFrameTimingsByFilename.Find(Filename);
		const double WorldElapsedTime = Timing != nullptr ? Timing->Key : -1.0;
		const int32 WorldTickCounter = Timing != nullptr ? Timing->Value : -1;
		if (WorldElapsedTime >= 0.0)
		{
			++FramesWithClock;
		}

		const TSharedRef<FJsonObject> TimingObj = MakeShared<FJsonObject>();
		TimingObj->SetStringField(TEXT("file"), Filename);
		const int32* const RowMp4Frame = Mp4FrameByFilename.Find(Filename);
		if (RowMp4Frame != nullptr || (bRowsAreMp4Frames && RowIndex < FilmedClient.DeliveredFrameCount))
		{
			TimingObj->SetNumberField(TEXT("mp4_frame"), RowMp4Frame != nullptr ? *RowMp4Frame : RowIndex);
		}
		else
		{
			TimingObj->SetField(TEXT("mp4_frame"), MakeShared<FJsonValueNull>());
		}
		TimingObj->SetNumberField(TEXT("world_elapsed_time"), WorldElapsedTime);
		TimingObj->SetNumberField(TEXT("world_tick_counter"), WorldTickCounter);
		// Wall clock beside the world clock, so the same two numbers the frame carries burned into
		// its pixels are also machine-readable. A world step and a wall step that disagree is what
		// separates "the sim advanced unevenly" from "something outside the engine took the time".
		const double* const WallClock = FilmedClient.CapturedFrameWallClockByFilename.Find(Filename);
		TimingObj->SetNumberField(TEXT("wall_clock_time"),
			WallClock != nullptr ? *WallClock : -1.0);

		// manifest v6: the engine frame and the drawn world's game time. engine_frame is the
		// counter a script's get_frame_count() and a drive's start_frame/end_frame are in, so a
		// row joins a script's own samples without inferring an offset; world_time_seconds is on
		// the get_time_seconds epoch. Only written into a v6 file: a backfill of an older run
		// republishes that run's version, whose rows never had these keys.
		if (ActiveManifestVersion >= FirstEngineClockManifestVersion)
		{
			const FPlayCheckFrameEngineClock* const EngineClock = FilmedClient.CapturedFrameEngineClockByFilename.Find(Filename);
			TimingObj->SetNumberField(TEXT("engine_frame"),
				EngineClock != nullptr ? static_cast<double>(EngineClock->EngineFrame) : -1.0);
			TimingObj->SetNumberField(TEXT("world_time_seconds"),
				EngineClock != nullptr ? EngineClock->WorldTimeSeconds : -1.0);
		}

		// The text index: the mean absolute per-channel difference between this frame's composed
		// tile and the previous ROW's, in 0..255 channel units, so a reader can scan the whole
		// capture as text and open only the frames that matter. ComposeContactSheetsNative takes
		// it between the tile resize and the tile restamp; see the comment there for why that
		// window is the only honest one and why the composer is the only seam that is present on
		// every path, realtime and backfill included.
		//
		// "difference" and "mean_abs", not a noun anybody could read as a verdict on the shot:
		// this is a raw difference with no camera compensation of any kind, so an orbiting lens
		// saturates it with nothing in the scene moving. Naming it for the subject's motion would
		// encode that as a lie; naming it for the operation and the statistic keeps it honest.
		// "previous ROW" and not "previous engine frame" for the same reason the camera step says
		// "step" and not "velocity": rows are every=N ticks or sample_every fed frames apart,
		// and both spacings are already in this manifest for a reader that wants to normalise.
		//
		// THE FLOOR IS NOT ZERO, AND IT IS MEASURED. The composer cuts its tiles from the CLEAN
		// full-resolution PNGs, before the stamp pass, so what remains in a static shot's
		// difference is the renderer's own temporal noise and PNG rounding. Measured 2026-09-25
		// on this build, in one session, on UNCONSTRAINED frames (the staged camera fills the
		// viewport, 1381x1216, no letterbox, its fov=90 pinned horizontal), over a staged camera
		// HELD on a scene with nothing driving it (camera_step_distance_uu 0.0 on every row): a
		// MEDIAN OF 0.06, and the largest single row was also 0.06
		// (motion56_static_fixed/20260925-132858). The same session's orbiting shot at 15.7 uu
		// per frame read a MEDIAN OF 5.29 (motion56_moving_fixed/20260925-132813) and its
		// realtime twin 3.34 (motion56_moving_realtime/20260925-132835). A held shot filmed while
		// auto-exposure is still converging is NOT at the floor: the first session on this build
		// read a smooth decay from 0.66 to 0.29 (motion56_static_fixed/20260925-131904) as the
		// frame brightness climbed 130 -> 146, uniform over sky and ground. History: the build
		// whose fov= followed the local player's MaintainYFOV (about 65 degrees horizontal) read
		// 0.06 / 0.09 / 4.36 / 2.93; the letterboxed build, whose top and bottom 40.7% of every
		// frame was black, read 0.22 / 0.35 / 2.30 / 1.76; before the reorder, when the composer
		// read the already-stamped frames, the six-line burn-in's changing digits alone put the
		// floor at 0.41 -- the index was measuring our own overlay. Treat a whole column near 0.1
		// as "nothing moved", not as "something small moved", and a smooth monotone decay on a
		// held camera as exposure settling.
		const double* const FrameDifference = FilmedClient.CapturedFrameMotionByFilename.Find(Filename);
		double FilmedFrameDifference = 0.0;
		const TSharedPtr<FJsonValue>* const FilmedValue = FilmedFrameDifferences.Find(Filename);
		if (bFilmedFramesStamped)
		{
			if (FilmedValue != nullptr && FilmedValue->IsValid() && (*FilmedValue)->TryGetNumber(FilmedFrameDifference))
			{
				++FramesWithDifference;
				TimingObj->SetNumberField(TEXT("frame_difference_mean_abs"), FilmedFrameDifference);
			}
			else
			{
				TimingObj->SetField(TEXT("frame_difference_mean_abs"), MakeShared<FJsonValueNull>());
			}
		}
		else if (FrameDifference != nullptr)
		{
			++FramesWithDifference;
			TimingObj->SetNumberField(TEXT("frame_difference_mean_abs"), *FrameDifference);
		}
		else
		{
			TimingObj->SetField(TEXT("frame_difference_mean_abs"), MakeShared<FJsonValueNull>());
		}

		// The staged camera and its subject; UE::PlayCheck::WriteCameraRowFields sets out each key's form, shared with mp4_frames.jsonl.
		const FPlayCheckFrameCameraSample* const CameraSample =
			FilmedClient.CapturedFrameCameraByFilename.Find(Filename);
		if (CameraSample != nullptr)
		{
			++FramesWithCamera;
			if (!CameraSample->SubjectId.IsEmpty())
			{
				++FramesWithSubject;
			}
		}
		UE::PlayCheck::WriteCameraRowFields(*TimingObj, CameraSample, CameraStep);

		if (bWriteInputFields)
		{
			if (bBackfillRun)
			{
				const TSharedPtr<FJsonObject>* const FilmedRow = FilmedInputRows.Find(Filename);
				for (const TCHAR* const InputKey : { TEXT("input_held"), TEXT("input_events"), TEXT("input_unregistered") })
				{
					const TSharedPtr<FJsonValue> FilmedInputValue = FilmedRow != nullptr ? (*FilmedRow)->TryGetField(InputKey) : nullptr;
					TimingObj->SetField(InputKey, FilmedInputValue.IsValid() ? FilmedInputValue : MakeShared<FJsonValueNull>());
				}
			}
			else if (InputFrames != nullptr && InputFrames->Frames[RowIndex].EngineFrame != INDEX_NONE)
			{
				const FPlayCheckInputFrameState& InputFrame = InputFrames->Frames[RowIndex];
				UE::PlayCheck::WriteInputRowFields(*TimingObj, FilmedClient.InputRecord, InputFrame);
				++RowsWithInputState;
				if (InputFrame.Channels.ContainsByPredicate([](const FPlayCheckInputChannelFrame& Channel) { return Channel.bHeld; }))
				{
					++RowsWithHeldInput;
				}
			}
			else
			{
				UE::PlayCheck::WriteInputRowNull(*TimingObj);
			}
		}

		if (bBackfillRun)
		{
			// A backfill settles nothing: each row keeps the flag it was filmed with.
			const TSharedPtr<FJsonObject>* const FilmedRow = FilmedInputRows.Find(Filename);
			FString FilmedReason;
			if (FilmedRow != nullptr && (*FilmedRow)->TryGetStringField(TEXT("lighting_unsettled"), FilmedReason))
			{
				TimingObj->SetStringField(TEXT("lighting_unsettled"), FilmedReason);
			}
		}
		else
		{
			double RowEngineFrame = -1.0;
			TimingObj->TryGetNumberField(TEXT("engine_frame"), RowEngineFrame);
			// A Realtime still without readings keeps the -1 sentinel in its row, but its own engine frame is retained.
			if (const int64* const StillFrame = RowEngineFrame < 0.0 ? FilmedClient.RealtimeStillEngineFrameByFilename.Find(Filename) : nullptr)
			{
				RowEngineFrame = static_cast<double>(*StillFrame);
			}
			if (const FString* const UnsettledReason = FindLightingUnsettledReason(RowEngineFrame))
			{
				TimingObj->SetStringField(TEXT("lighting_unsettled"), *UnsettledReason);
			}
		}
		FrameTimingsArray.Add(MakeShared<FJsonValueObject>(TimingObj));
	}
	JsonObj->SetArrayField(TEXT("frame_timings"), FrameTimingsArray);
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: frame_timings written -- %d of %d frames carried a real world clock, %d were sentinels; %d carried a camera sample (%d of those a staged subject), %d were camera sentinels; %d of %d rows carried a real frame_difference_mean_abs, %d were null",
		FramesWithClock, SortedFilenames.Num(), SortedFilenames.Num() - FramesWithClock,
		FramesWithCamera, FramesWithSubject, SortedFilenames.Num() - FramesWithCamera,
		FramesWithDifference, SortedFilenames.Num(), SortedFilenames.Num() - FramesWithDifference);
	if (bWriteInputFields && !bBackfillRun)
	{
		// What PlayCheck sent, as the rows name it: the game's readings of the actions a key reaches are left out.
		const int32 UsedSentInputs = InputFrames != nullptr
			? static_cast<int32>(Algo::CountIf(InputFrames->UsedInputs, [&FilmedClient](const int32 InputIndex)
			{
				return !UE::PlayCheck::IsKeyReach(FilmedClient.InputRecord.Inputs[InputIndex]);
			}))
			: 0;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: input fields for player %d -- %d of %d rows carried input state (%d holding an input, %d input(s) used in the saved range); the rest are null (%ls)",
			FilmedClient.Player.Number, RowsWithInputState, SortedFilenames.Num(), RowsWithHeldInput, UsedSentInputs,
			!ActiveOptions.bInputData ? TEXT("input_data is off") : ActiveOptions.bRealtime ? TEXT("realtime rows carry no input state") : TEXT("rows with no engine clock"));
	}

	// The warnings and errors logged while the run filmed, failed runs included. A backfill films
	// nothing, so it keeps the reloaded manifest's log_summary through FilmingFields below instead.
	if (!bBackfillRun)
	{
		JsonObj->SetObjectField(TEXT("log_summary"), MakeLogSummaryJson());
		JsonObj->SetArrayField(TEXT("frame_limits_held"), MakeFrameLimitsHeldJson(FrameLimitsHeldByConsole));
	}

	// A backfill's options say how to rebuild the sheets and the mp4, not how the frames were filmed,
	// so the fields that record the filming come back verbatim from the manifest it reloaded.
	if (bBackfillRun && ReloadedManifestRoot.IsValid())
	{
		static const TCHAR* const FilmingFields[] = {
			TEXT("label"), TEXT("interval_render_frames"), TEXT("warmup_frames"), TEXT("show_ui"), TEXT("timecode"),
			TEXT("timecode_scale"), TEXT("camera_telemetry"), TEXT("requested_frames"), TEXT("input_data"), TEXT("input"),
			TEXT("input_burn_in"), TEXT("input_burn_in_status"), TEXT("log_summary"), TEXT("frame_limits_held"),
			TEXT("gpu_recorder"), TEXT("capture_encoder_waits"), TEXT("capture_encoder_longest_wait_ms"),
		};
		int32 FieldsKept = 0;
		for (const TCHAR* const Field : FilmingFields)
		{
			if (const TSharedPtr<FJsonValue> Reloaded = ReloadedManifestRoot->TryGetField(Field))
			{
				JsonObj->SetField(Field, Reloaded);
				++FieldsKept;
			}
		}
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: backfill kept %d of %d filming fields from the reloaded manifest", FieldsKept, static_cast<int32>(UE_ARRAY_COUNT(FilmingFields)));
	}

	const FString ManifestPath = FilmedClient.OutputDirectory / TEXT("manifest.json");
	if (!SavePlayCheckManifestJson(JsonObj, ManifestPath))
	{
		return false;
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: wrote manifest_version=%d %ls (%d frames, %d sheets, mp4_status=%ls, codec=%ls)",
		ActiveManifestVersion, *ManifestPath, FilmedClient.DeliveredFrameCount, ComposedSheetFilenames.Num(),
		*Mp4StatusDuringRun, *CodecStr);
	return true;
}

TArray<FPlayCheckPlayer> FPlayCheckBurstManager::CollectPlayersAtBeginExcept(const TConstArrayView<int32> ExcludedNumbers) const
{
	TArray<FPlayCheckPlayer> Players;
	for (const FPlayCheckPlayer& Player : PlayersAtBegin)
	{
		if (!ExcludedNumbers.Contains(Player.Number))
		{
			Players.Add(Player);
		}
	}
	return Players;
}

TArray<int32> FPlayCheckBurstManager::CollectFilmedPlayerNumbers() const
{
	TArray<int32> FilmedPlayerNumbers;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		FilmedPlayerNumbers.Add(FilmedClient.Player.Number);
	}
	return FilmedPlayerNumbers;
}

TArray<int32> FPlayCheckBurstManager::CollectOtherPlayerNumbers() const
{
	TArray<int32> OtherPlayerNumbers;
	for (const FPlayCheckPlayer& Player : CollectPlayersAtBeginExcept(CollectFilmedPlayerNumbers()))
	{
		OtherPlayerNumbers.Add(Player.Number);
	}
	return OtherPlayerNumbers;
}

FPlayCheckBurstClientResult FPlayCheckBurstManager::MakePipelineClientResult() const
{
	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	FPlayCheckBurstClientResult Share;
	Share.Player = FilmedClient.PlayerRef;
	Share.OutputDirectory = FilmedClient.OutputDirectory;
	Share.ManifestPath = FilmedClient.OutputDirectory / TEXT("manifest.json");
	for (const FString& SheetFilename : ComposedSheetFilenames)
	{
		Share.ContactSheetPaths.Add(FilmedClient.OutputDirectory / SheetFilename);
	}
	Share.OverviewSheetPath = ComposedOverviewSheetFilename.IsEmpty()
		? FString()
		: FilmedClient.OutputDirectory / ComposedOverviewSheetFilename;
	Share.Mp4Status = Mp4StatusDuringRun;
	Share.Mp4Path = Mp4StatusDuringRun == TEXT("ok")
		? FilmedClient.OutputDirectory / FString::Printf(TEXT("%s.mp4"), *ActiveTag)
		: FString();
	Share.Mp4FramesPath = FilmedClient.Mp4FramesFilename.IsEmpty() ? FString() : FilmedClient.OutputDirectory / FilmedClient.Mp4FramesFilename;
	Share.Mp4Error = Mp4ErrorDuringRun;
	Share.Mp4CodecUsed = ResolveMp4CodecLabel();
	Share.FrameCount = FilmedClient.DeliveredFrameCount;
	Share.MissingFrameCount = FilmedClient.MissingFrameFilenames.Num();
	Share.FramesNotDrawn = FilmedClient.FramesNotDrawn;
	Share.MissingFrameReasons = FilmedClient.LostFrameReasons;
	Share.FailureCause = FilmedClient.FailureCause;
	Share.FrameSize = FilmedClient.FrameSize;
	Share.FrameSource = FilmedClient.FrameSource;
	Share.ShotsEnded = CollectShotsEnded(FilmedClient);
	return Share;
}

void FPlayCheckBurstManager::ResetPipelineState()
{
	check(!Mp4Encode.IsValid());
	check(!StampPass.IsValid());
	check(!SheetCompose.IsValid());
	check(!Mp4StillsWrite.IsValid());
	bStampPassDone = false;
	StampedCount = 0;
	StampWaitTickCount = 0;
	bSheetsComposed = false;
	Mp4StillsError.Reset();
	// Each client derives, lays out and renders its own burn-in in its own turn.
	InputBurnIn.Reset();
	bInputBurnInDecided = false;
	ResetComposedSheets();
	Mp4StatusDuringRun.Reset();
	bMp4EncodeAttempted = false;
	Mp4ErrorDuringRun.Reset();
	Mp4NoteDuringRun.Reset();
	ResolvedPlaybackFpsRequested = 0;
	ResolvedPlaybackFpsUsed = 0;
}

void FPlayCheckBurstManager::FinishPipelineClient()
{
	check(FilmedClients.Num() > 1);
	// As on a single-player run's success: nothing after the frames needs a foreground-rate editor.
	RestoreThrottleIfEngaged();

	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	const bool bManifestWritten = WritePipelineClientManifestAndShare();
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: token=%llu finished client %d of %d, player %d -- %d frames, %d missing, %d not drawn, %d sheets, mp4_status=%ls, manifest %ls",
		ActiveRunToken, PipelineClientIndex + 1, FilmedClients.Num(), FilmedClient.Player.Number, FilmedClient.DeliveredFrameCount,
		FilmedClient.MissingFrameFilenames.Num(), FilmedClient.FramesNotDrawn, ComposedSheetFilenames.Num(), *Mp4StatusDuringRun,
		bManifestWritten ? TEXT("written") : TEXT("NOT written"));
	if (!bManifestWritten && MultiClientFailureReason.IsEmpty())
	{
		MultiClientFailureReason = FString::Printf(TEXT("manifest_write_failed: player %d"), FilmedClient.Player.Number);
	}
	AdvanceMultiClientPipeline();
}

bool FPlayCheckBurstManager::WritePipelineClientManifestAndShare()
{
	const bool bManifestWritten = WriteManifestV2();
	FPlayCheckBurstClientResult Share = MakePipelineClientResult();
	const FString TempManifestPath = Share.ManifestPath + TEXT(".tmp");
	if (!bManifestWritten && FPaths::FileExists(TempManifestPath))
	{
		Share.ManifestPath = TempManifestPath;
	}
	if (!bManifestWritten)
	{
		// No manifest in place drops this client's frame PNGs, so they stay.
		PipelineClient().bFramePngsDropped = false;
	}
	CompletedClientResults.Add(Share);
	return bManifestWritten;
}

void FPlayCheckBurstManager::AdvanceMultiClientPipeline()
{
	check(FilmedClients.Num() > 1);
	if (PipelineClientIndex + 1 < FilmedClients.Num())
	{
		++PipelineClientIndex;
		ResetPipelineState();
		State = EPlayCheckBurstState::ComposingSheets;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: token=%llu composing client %d of %d next, player %d (%ls)",
			ActiveRunToken, PipelineClientIndex + 1, FilmedClients.Num(), PipelineClient().Player.Number, *PipelineClient().OutputDirectory);
		return;
	}
	LaunchCrossClientStage();
}

bool FPlayCheckBurstManager::WriteMultiClientManifest(const FString& FailureReason)
{
	const TSharedRef<FJsonObject> JsonObj = MakeShared<FJsonObject>();
	// A different KIND of manifest, named first so a reader dispatches on it before anything else: it
	// describes the run and points at one complete single_client manifest per filmed player.
	JsonObj->SetStringField(TEXT("manifest_kind"), TEXT("multi_client"));
	JsonObj->SetNumberField(TEXT("manifest_version"), ActiveManifestVersion);
	JsonObj->SetStringField(TEXT("tag"), ActiveTag);
	JsonObj->SetStringField(TEXT("run_timestamp"), ActiveRunTimestamp);
	JsonObj->SetStringField(TEXT("label"), ActiveOptions.Label);
	JsonObj->SetStringField(TEXT("timing_mode"), ActiveTimingModeName);
	JsonObj->SetStringField(TEXT("pacing"), ActiveTimingModeName == TEXT("fixed") ? TEXT("world_time") : TEXT("realtime"));
	JsonObj->SetNumberField(TEXT("fixed_fps"), FMath::Max(1, ActiveOptions.FixedFps));
	JsonObj->SetNumberField(TEXT("slomo_factor"), ActiveOptions.SlomoFactor);
	// The run's slowed world and the range over every filmed world; each client's own record is in its
	// clients[] entry and its manifest.
	JsonObj->SetField(TEXT("time_dilation"), MakeRunTimeDilationJson());
	JsonObj->SetBoolField(TEXT("show_ui"), ActiveOptions.bShowUI);
	// The clients' common resolution and frame source, null where they differ; each client's own are in its entry. mp4_size
	// is combined.mp4's.
	check(!FilmedClients.IsEmpty());
	const bool bClientsShareResolution = Algo::AllOf(FilmedClients, [this](const FPlayCheckFilmedClient& FilmedClient)
	{
		return FilmedClient.Resolution == FilmedClients[0].Resolution;
	});
	const bool bClientsShareFrameSource = Algo::AllOf(FilmedClients, [this](const FPlayCheckFilmedClient& FilmedClient)
	{
		return FilmedClient.FrameSource == FilmedClients[0].FrameSource;
	});
	JsonObj->SetField(TEXT("resolution"), bClientsShareResolution ? MakeSizeJson(FilmedClients[0].Resolution) : MakeSizeJson({}));
	JsonObj->SetField(TEXT("frame_source"), MakeStringOrNullJson(bClientsShareFrameSource ? FilmedClients[0].FrameSource : FString()));
	JsonObj->SetField(TEXT("mp4_size"), CrossClientRecord.CombinedMp4Status == TEXT("ok")
		? MakeSizeJson(FIntPoint(CrossClientRecord.CombinedWidth, CrossClientRecord.CombinedHeight))
		: MakeSizeJson({}));
	JsonObj->SetNumberField(TEXT("requested_frames"), RequestedFrameCount);
	WriteSessionPlaySettingsFields(*JsonObj);
	if (bTimeDilationSetByCapture)
	{
		JsonObj->SetStringField(TEXT("slowed_world"), SlowedWorldName);
	}
	else
	{
		JsonObj->SetField(TEXT("slowed_world"), MakeShared<FJsonValueNull>());
	}
	JsonObj->SetArrayField(TEXT("slowed_worlds"), MakeSlowedWorldsJson());
	if (FailureReason.IsEmpty())
	{
		JsonObj->SetField(TEXT("failure_reason"), MakeShared<FJsonValueNull>());
	}
	else
	{
		JsonObj->SetStringField(TEXT("failure_reason"), FailureReason);
	}

	// One entry per filmed player, ascending by number, each naming its folder relative to this manifest.
	// Every engine_frame in one client's frame_timings[] appears in the others': all are drawn on one tick.
	TArray<TSharedPtr<FJsonValue>> ClientsArray;
	for (int32 ClientIndex = 0; ClientIndex < FilmedClients.Num(); ++ClientIndex)
	{
		const FPlayCheckFilmedClient& FilmedClient = FilmedClients[ClientIndex];
		const FPlayCheckBurstClientResult* const Share = CompletedClientResults.IsValidIndex(ClientIndex) ? &CompletedClientResults[ClientIndex] : nullptr;
		const FString Directory = FPaths::GetCleanFilename(FilmedClient.OutputDirectory);
		const TSharedRef<FJsonObject> ClientObj = MakeFilmedPlayerJson(FilmedClient);
		ClientObj->SetStringField(TEXT("directory"), Directory);
		ClientObj->SetStringField(TEXT("manifest_path"), Directory / TEXT("manifest.json"));
		ClientObj->SetNumberField(TEXT("frames_delivered"), FilmedClient.DeliveredFrameCount);
		ClientObj->SetNumberField(TEXT("missing_frame_count"), FilmedClient.MissingFrameFilenames.Num());
		ClientObj->SetNumberField(TEXT("frames_not_drawn"), FilmedClient.FramesNotDrawn);
		ClientObj->SetObjectField(TEXT("missing_frame_reasons"), MakeLostFrameReasonsJson(FilmedClient.LostFrameReasons));
		ClientObj->SetField(TEXT("failure_cause"), MakeStringOrNullJson(FilmedClient.FailureCause));
		WriteShotFields(*ClientObj, FilmedClient);
		ClientObj->SetStringField(TEXT("mp4_status"), Share != nullptr ? Share->Mp4Status : FString(TEXT("aborted")));
		ClientObj->SetField(TEXT("frame_size"), MakeSizeJson(FilmedClient.FrameSize));
		ClientObj->SetField(TEXT("resolution"), MakeSizeJson(FilmedClient.Resolution));
		ClientObj->SetField(TEXT("frame_source"), MakeStringOrNullJson(FilmedClient.FrameSource));
		ClientObj->SetField(TEXT("mp4_size"), Share != nullptr && Share->Mp4Status == TEXT("ok") ? MakeSizeJson(FilmedClient.Mp4Size) : MakeSizeJson({}));
		// The client's per-frame mp4 index, whose lines its shots_ended first_mp4_frame_after name; null without one.
		if (FilmedClient.Mp4FramesFilename.IsEmpty())
		{
			ClientObj->SetField(TEXT("mp4_frames_path"), MakeShared<FJsonValueNull>());
		}
		else
		{
			ClientObj->SetStringField(TEXT("mp4_frames_path"), Directory / FilmedClient.Mp4FramesFilename);
		}
		ClientObj->SetField(TEXT("time_dilation"), MakeTimeDilationJson(FilmedClient));
		ClientsArray.Add(MakeShared<FJsonValueObject>(ClientObj));
	}
	JsonObj->SetArrayField(TEXT("clients"), ClientsArray);

	// The grid an agent compares clients on in one image load, and the combined video for people.
	JsonObj->SetObjectField(TEXT("cross_client_grid"), MakeCrossClientGridJson());
	JsonObj->SetObjectField(TEXT("combined"), MakeCombinedJson());

	// The log is the process's, not a client's, so this is the same record each client's manifest carries.
	JsonObj->SetObjectField(TEXT("log_summary"), MakeLogSummaryJson());
	JsonObj->SetArrayField(TEXT("frame_limits_held"), MakeFrameLimitsHeldJson(FrameLimitsHeldByConsole));

	JsonObj->SetArrayField(TEXT("other_players"), MakeOtherPlayersJson(CollectPlayersAtBeginExcept(CollectFilmedPlayerNumbers())));

	const FString ManifestPath = ActiveOutputDirectory / TEXT("manifest.json");
	if (!SavePlayCheckManifestJson(JsonObj, ManifestPath))
	{
		return false;
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: wrote the multi_client manifest %ls (manifest_version=%d, %d clients, %d requested frames%ls%ls)",
		*ManifestPath, ActiveManifestVersion, FilmedClients.Num(), RequestedFrameCount,
		FailureReason.IsEmpty() ? TEXT("") : TEXT(", failed: "), *FailureReason);
	return true;
}

void FPlayCheckBurstManager::AbortMultiClientRun(const FString& FailureReason)
{
	check(FilmedClients.Num() > 1);
	// Restored before any manifest is written, so every one records the restore.
	RestoreFixedTimestepIfEngaged();
	RestoreTimeDilationIfEngaged();
	RestoreThrottleIfEngaged();
	// Likewise the log listener, so every manifest carries the run's log_summary.
	FinishRunLog();
	// A run aborted while it still filmed never reached the step that resolves the rate its frames play at.
	if (ResolvedPlaybackFpsUsed <= 0)
	{
		ResolvedPlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
		ResolvedPlaybackFpsUsed = ComputeRunPlaybackFps();
	}
	WritePipelineClientManifestAndShare();
	// The abort is what ended the run, so it leads the reason, whose first token is what every aborted client's
	// mp4_status records; a client that had already failed is named after it.
	const FString EarlierFailureReason = MakeMultiClientRunFailureReason();
	const FString RunFailureReason = EarlierFailureReason.IsEmpty()
		? FailureReason
		: FString::Printf(TEXT("%s; earlier: %s"), *FailureReason, *EarlierFailureReason);
	UE_LOGF(LogPlayCheck, Warning,
		"FPlayCheckBurstManager: token=%llu aborted during player %d's share of the run (%ls)",
		ActiveRunToken, PipelineClient().Player.Number, *RunFailureReason);
	CompleteMultiClientRun(false, RunFailureReason);
}

void FPlayCheckBurstManager::CompleteMultiClientRun(const bool bSuccess, const FString& FailureReason)
{
	check(FilmedClients.Num() > 1);
	RestoreFixedTimestepIfEngaged();
	RestoreTimeDilationIfEngaged();
	RestoreThrottleIfEngaged();
	FinishRunLog();

	// The clients the pipeline never reached -- the run was aborted first -- still get a manifest, so every
	// client_<N>/ folder describes the frames it holds, at the rate they play at.
	//
	// An abort during the post-capture passes (module shutdown; a world teardown lets them carry on) composes
	// and stamps each such client's frames first when they are owed a stamp (timecode on), as AbortActiveRun
	// does for the client it interrupted: a Postprocess() backfill rebuilds sheets and an mp4 but never stamps,
	// so frames left unstamped here would stay unstamped, and stamping before the sheets are composed would
	// smear the burn-in into every tile. Frames owed no stamp lose nothing a backfill cannot rebuild. A run
	// aborted while it still filmed leaves every client's frames as they are, as a single-player run does.
	//
	// mp4_status keeps its documented aborted:<reason> form: the reason's leading token, without any detail after it.
	const bool bAbortedAfterCapture = State == EPlayCheckBurstState::ComposingSheets || State == EPlayCheckBurstState::EncodingMp4;
	int32 AbortTokenLength = 0;
	while (AbortTokenLength < FailureReason.Len()
		&& (FChar::IsAlnum(FailureReason[AbortTokenLength]) || FailureReason[AbortTokenLength] == TEXT('_')))
	{
		++AbortTokenLength;
	}
	const FString AbortToken = FailureReason.Left(AbortTokenLength);
	// A run that ended before its top-level stage says so in both of the stage's records.
	if (!bCrossClientStageRan)
	{
		CrossClientRecord = FPlayCheckCrossClientRecord();
		CrossClientRecord.GridStatus = TEXT("skipped:run_ended_before_it");
		for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
		{
			CrossClientRecord.GridTileErrors.Append(FilmedClient.GridTileErrors);
		}
		CrossClientRecord.CombinedMp4Status = FString::Printf(TEXT("aborted:%s"), *AbortToken);
	}
	while (CompletedClientResults.Num() < FilmedClients.Num())
	{
		PipelineClientIndex = CompletedClientResults.Num();
		ResetPipelineState();
		ResolvedPlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
		ResolvedPlaybackFpsUsed = ComputeRunPlaybackFps();
		ForgetUnwrittenMp4Stills(PipelineClient());
		// Not a recorder client's: its sheets would be cut from its mp4 on this thread, and its stills take no stamp.
		if (bAbortedAfterCapture && ActiveOptions.bTimecode && !PipelineClient().CapturedFrameFilenames.IsEmpty() && !PipelineClient().bRecorderRows)
		{
			const double FinishStartSeconds = FPlatformTime::Seconds();
			SheetGlyphAtlas = GetStampGlyphAtlas();
			bSheetsComposed = ComposeContactSheetsNative(FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper")));
			if (bSheetsComposed)
			{
				LaunchStampPass();
				StampPass->Task.Wait();
				CollectStampPass();
			}
			else
			{
				ResetComposedSheets();
			}
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: token=%llu ended before player %d's post-capture passes -- composed its sheets ok=%d (%d sheets) and stamped %d of %d frames in %.1f ms, so its folder stays recoverable by a backfill%ls",
				ActiveRunToken, PipelineClient().Player.Number, bSheetsComposed ? 1 : 0, ComposedSheetFilenames.Num(), StampedCount,
				PipelineClient().CapturedFrameFilenames.Num(), (FPlatformTime::Seconds() - FinishStartSeconds) * 1000.0,
				bSheetsComposed ? TEXT("") : TEXT("; the frames are left unstamped so a backfill composes clean sheets"));
		}
		Mp4StatusDuringRun = FString::Printf(TEXT("aborted:%s"), *AbortToken);
		if (PipelineClient().bRecorderRows && PipelineClient().RealtimeMp4Status == TEXT("ok"))
		{
			// Its rows are frames of the mp4 its recorder finished.
			Mp4StatusDuringRun = PipelineClient().RealtimeMp4Status;
			Mp4NoteDuringRun = PipelineClient().RealtimeMp4Note;
		}
		const bool bClientManifestWritten = WritePipelineClientManifestAndShare();
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: token=%llu ended before player %d's mp4 pass ran (%ls) -- its %d frames stay in %ls with %ls manifest",
			ActiveRunToken, PipelineClient().Player.Number, *FailureReason, PipelineClient().DeliveredFrameCount,
			*PipelineClient().OutputDirectory, bClientManifestWritten ? TEXT("an aborted") : TEXT("no"));
	}

	const bool bTopManifestWritten = WriteMultiClientManifest(FailureReason);

	FPlayCheckBurstResult Result;
	Result.RunToken = ActiveRunToken;
	Result.LogErrorCount = RunLogErrorCount;
	Result.LogWarningCount = RunLogWarningCount;
	Result.LogScriptErrorCount = RunLogScriptErrorCount;
	Result.LogTopMessages = RunLogTopMessages;
	Result.Tag = ActiveTag;
	Result.RunTimestamp = ActiveRunTimestamp;
	Result.OutputDirectory = ActiveOutputDirectory;
	Result.ManifestPath = ActiveOutputDirectory / TEXT("manifest.json");
	const FString TempManifestPath = Result.ManifestPath + TEXT(".tmp");
	if (!bTopManifestWritten && FPaths::FileExists(TempManifestPath))
	{
		Result.ManifestPath = TempManifestPath;
	}
	Result.Clients = CompletedClientResults;
	Result.OtherPlayers = CollectOtherPlayerNumbers();
	// Run-level figures over every client: the frames each one delivered (the fewest, so the number is true
	// of every client) and every frame missing anywhere. The run's overview is the cross-client grid and its
	// mp4 is combined.mp4; each client's own are in Clients.
	Result.FrameCount = MAX_int32;
	for (const FPlayCheckBurstClientResult& Share : CompletedClientResults)
	{
		Result.FrameCount = FMath::Min(Result.FrameCount, Share.FrameCount);
		Result.MissingFrameCount += Share.MissingFrameCount;
		for (const TPair<FString, int32>& Lost : Share.MissingFrameReasons)
		{
			Result.MissingFrameReasons.FindOrAdd(Lost.Key) += Lost.Value;
		}
	}
	Result.OverviewSheetPath = CrossClientRecord.GridStatus == TEXT("ok")
		? ActiveOutputDirectory / CrossClientRecord.GridFilename
		: FString();
	// A combined.mp4 written without some player's footage is still published: what the other players show is the trace of
	// what went wrong.
	Result.Mp4Status = GetCombinedMp4Status(CrossClientRecord);
	Result.Mp4Path = CrossClientRecord.CombinedMp4Status == TEXT("ok")
		? ActiveOutputDirectory / CrossClientRecord.CombinedMp4Filename
		: FString();
	Result.Mp4MissingPlayers = CrossClientRecord.CombinedMissingPlayers;
	Result.FailureCause = MakeRunFailureCause();
	Result.bLightingRecipeSuppressed = bLightingRecipeSuppressedAtEnd;
	Result.Mp4Error = CrossClientRecord.CombinedMp4Error;
	// Mp4FramesPath stays empty: combined.mp4 has no index, and each client's is in Clients.
	Result.Mp4CodecUsed = CrossClientRecord.CombinedMp4Status == TEXT("ok") || CrossClientRecord.CombinedMp4Status == TEXT("failed")
		? FString(TEXT("h264_mf"))
		: FString(TEXT("none"));
	// The rate every client's frames play at, whichever client the run ended on and whether or not that one
	// reached the step that resolves it (a run filming several is never a backfill).
	Result.PlaybackFpsUsed = ComputeRunPlaybackFps();
	Result.PlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
	Result.bSuccess = bSuccess && bTopManifestWritten;
	Result.FailureReason = bTopManifestWritten ? FailureReason
		: FailureReason.IsEmpty() ? FString(TEXT("manifest_write_failed")) : FailureReason;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: %ls token=%llu over %d filmed clients -- %d frames each at least, %d missing in all, mp4_status=%ls%ls%ls",
		Result.bSuccess ? TEXT("completed") : TEXT("failed"), ActiveRunToken, FilmedClients.Num(), Result.FrameCount,
		Result.MissingFrameCount, *Result.Mp4Status, Result.FailureReason.IsEmpty() ? TEXT("") : TEXT(", reason: "), *Result.FailureReason);
	// Last: the top-level stage has read the frames and every client's manifest is written, so each dropped PNG is known.
	const EPlayCheckBurstState FinalState = Result.bSuccess ? EPlayCheckBurstState::Completed : EPlayCheckBurstState::Failed;
	PublishResult(MoveTemp(Result), FinalState);
}

// ------------------------------------------------------------------ the cross-client outputs
// A run filming several players ends with one top-level stage after every client's own passes: a grid an agent
// compares the clients on in one image load (<run>/cross_client_grid.png: one column per filmed player in
// ascending number, one row per shared moment, tiles cut from the clean frames) and a video for people
// (<run>/combined.mp4: every moment, every client side by side). Both are labelled through the tile-label path,
// PlayCheckTimecodeFont::DrawText, and carry no input markers.

// One filmed client's share of the top-level stage, moved or copied out of its record, so the worker reads
// nothing the run owns.
struct FPlayCheckCrossClientInputClient
{
	int32 Number = 0;
	TArray<FPlayCheckGridTile> GridTiles;
	TArray<FString> GridTileLabels;
	TArray<FPlayCheckGridTileError> GridTileErrors;
	// Fixed and Dilation: every delivered frame, stamped by now, by engine_frame ascending.
	TArray<TPair<int64, FString>> FramePathsByEngineFrame;
	FIntPoint FrameSize = FIntPoint::ZeroValue;
	// Realtime: the client's NVENC mp4 when it is "ok", and the wall clock of its first sample.
	FString Mp4Path;
	double FirstFrameWallClock = -1.0;
};

struct FPlayCheckCrossClientInput
{
	// The anti-aliased glyphs the grid header, the grid tile labels and the combined labels are drawn with; null keeps the
	// 5x7 font. Obtained on the game thread before the stage launches.
	TSharedPtr<const FPlayCheckGlyphAtlas> GlyphAtlas;
	FString RunDirectory;
	FString GridSkipReason;
	int32 GridRowCount = 0;
	int32 TileHeight = 0;
	int32 Fps = 0;
	bool bRealtime = false;
	TArray<FPlayCheckCrossClientInputClient> Clients;
};

// The combined video's canvas: ceil(sqrt(N)) columns by ceil(N / columns) rows of cells, each cell the largest
// filmed frame's aspect with a label band above it, so the "CLIENT <N>" label never covers a frame's own burned-in
// stamp. Cells are sized so the whole canvas already fits the encoder's largest frame, which it would otherwise
// scale down again on every frame.
struct FPlayCheckCombinedLayout
{
	int32 Columns = 0;
	int32 Rows = 0;
	int32 CellWidth = 0;
	int32 CellHeight = 0;
	int32 LabelScale = 0;
	int32 LabelBandHeight = 0;
	int32 CanvasWidth = 0;
	int32 CanvasHeight = 0;
};

static bool MakePlayCheckCombinedLayout(const int32 ClientCount, const FIntPoint& LargestFrameSize, FPlayCheckCombinedLayout& OutLayout,
	FString& OutError)
{
	check(ClientCount > 0);
	OutLayout.Columns = FMath::CeilToInt32(FMath::Sqrt(static_cast<double>(ClientCount)));
	OutLayout.Rows = FMath::DivideAndRoundUp(ClientCount, OutLayout.Columns);
	constexpr int32 MaxCanvasWidth = FPlayCheckMp4Encoder::MaxEncodedWidth;
	constexpr int32 MaxCanvasHeight = FPlayCheckMp4Encoder::MaxEncodedHeight;
	const double FitScale = FMath::Min3(1.0,
		static_cast<double>(MaxCanvasWidth) / (static_cast<double>(OutLayout.Columns) * LargestFrameSize.X),
		static_cast<double>(MaxCanvasHeight) / (static_cast<double>(OutLayout.Rows) * LargestFrameSize.Y));
	OutLayout.CellWidth = FMath::Max(1, FMath::FloorToInt32(LargestFrameSize.X * FitScale));
	OutLayout.CellHeight = FMath::Max(1, FMath::FloorToInt32(LargestFrameSize.Y * FitScale));
	OutLayout.LabelScale = FMath::Clamp(OutLayout.CellWidth / 320, 2, 6);
	OutLayout.LabelBandHeight = (PlayCheckTimecodeFont::GlyphHeight + 3) * OutLayout.LabelScale;
	// The label bands take their share of the height too.
	const int32 MaxCellHeight = MaxCanvasHeight / OutLayout.Rows - OutLayout.LabelBandHeight;
	if (MaxCellHeight < 16)
	{
		OutError = FString::Printf(TEXT("%d rows of client cells with %d-pixel label bands leave no room for a frame in a %dx%d video"),
			OutLayout.Rows, OutLayout.LabelBandHeight, MaxCanvasWidth, MaxCanvasHeight);
		return false;
	}
	if (OutLayout.CellHeight > MaxCellHeight)
	{
		OutLayout.CellWidth = FMath::Max(1, FMath::FloorToInt32(OutLayout.CellWidth * static_cast<double>(MaxCellHeight) / OutLayout.CellHeight));
		OutLayout.CellHeight = MaxCellHeight;
	}
	OutLayout.CanvasWidth = OutLayout.Columns * OutLayout.CellWidth;
	OutLayout.CanvasHeight = OutLayout.Rows * (OutLayout.LabelBandHeight + OutLayout.CellHeight);
	check(OutLayout.CanvasWidth <= MaxCanvasWidth && OutLayout.CanvasHeight <= MaxCanvasHeight);
	return true;
}

// What a client's cell shows: its latest frame fitted with its aspect kept, centred, black elsewhere; black before its first.
struct FPlayCheckCombinedCell
{
	// The frame's own pixels, or ResizedPixels; read until the frame it was fitted from changes.
	const FColor* Pixels = nullptr;
	int32 Width = 0;
	int32 Height = 0;
	TArray<FColor> ResizedPixels;
};

// Points the cell at a top-down BGRA frame, resized into the cell's own buffer only when it does not fit as it is.
static void FitPlayCheckFrameIntoCell(const TArray<FColor>& FramePixels, const int32 FrameWidth, const int32 FrameHeight,
	const int32 CellWidth, const int32 CellHeight, FPlayCheckCombinedCell& OutCell)
{
	const double FitScale = FMath::Min(static_cast<double>(CellWidth) / FrameWidth, static_cast<double>(CellHeight) / FrameHeight);
	const int32 FittedWidth = FMath::Clamp(FMath::RoundToInt(FrameWidth * FitScale), 1, CellWidth);
	const int32 FittedHeight = FMath::Clamp(FMath::RoundToInt(FrameHeight * FitScale), 1, CellHeight);
	OutCell.Pixels = FramePixels.GetData();
	if (FittedWidth != FrameWidth || FittedHeight != FrameHeight)
	{
		OutCell.ResizedPixels.SetNumUninitialized(FittedWidth * FittedHeight);
		const FImageView SourceView(FramePixels.GetData(), FrameWidth, FrameHeight, EGammaSpace::sRGB);
		const FImageView FittedView(OutCell.ResizedPixels.GetData(), FittedWidth, FittedHeight, EGammaSpace::sRGB);
		FImageCore::ResizeImage(SourceView, FittedView);
		OutCell.Pixels = OutCell.ResizedPixels.GetData();
	}
	OutCell.Width = FittedWidth;
	OutCell.Height = FittedHeight;
}

// The combined video's "CLIENT <N>" label bands, one per row of cells, each CanvasWidth x LabelBandHeight.
static TArray<TArray<FColor>> DrawPlayCheckCombinedLabels(const FPlayCheckCombinedLayout& Layout, const TArray<int32>& PlayerNumbers,
	const FPlayCheckGlyphAtlas* const LabelAtlas, PlayCheckTimecodeFont::FGlyphMissReport& GlyphMisses)
{
	TArray<TArray<FColor>> LabelBands;
	LabelBands.SetNum(Layout.Rows);
	for (TArray<FColor>& Band : LabelBands)
	{
		Band.Init(FColor::Black, Layout.CanvasWidth * Layout.LabelBandHeight);
	}
	for (int32 ClientIndex = 0; ClientIndex < PlayerNumbers.Num(); ++ClientIndex)
	{
		const FString Label = FString::Printf(TEXT("CLIENT %d"), PlayerNumbers[ClientIndex]);
		PlayCheckTimecodeFont::AccumulateGlyphMisses(GlyphMisses, PlayCheckTimecodeFont::DrawText(LabelBands[ClientIndex / Layout.Columns],
			Layout.CanvasWidth, Layout.LabelBandHeight, (ClientIndex % Layout.Columns) * Layout.CellWidth + Layout.LabelScale, 0, Label,
			Layout.LabelScale, LabelAtlas), Label);
	}
	return LabelBands;
}

// Row Row of a combined frame (cells under their label bands, ascending): a band row where it is, a row of cells in Scratch.
static const FColor* GetPlayCheckCombinedRow(const FPlayCheckCombinedLayout& Layout, const TArray<TArray<FColor>>& LabelBands,
	const TArray<FPlayCheckCombinedCell>& Cells, const int32 Row, FColor* const Scratch)
{
	const int32 GridRow = Row / (Layout.LabelBandHeight + Layout.CellHeight);
	const int32 RowInGridRow = Row % (Layout.LabelBandHeight + Layout.CellHeight);
	if (RowInGridRow < Layout.LabelBandHeight)
	{
		return LabelBands[GridRow].GetData() + RowInGridRow * Layout.CanvasWidth;
	}
	for (int32 Column = 0; Column < Layout.Columns; ++Column)
	{
		const int32 ClientIndex = GridRow * Layout.Columns + Column;
		const FPlayCheckCombinedCell* const Cell = Cells.IsValidIndex(ClientIndex) && Cells[ClientIndex].Pixels != nullptr ? &Cells[ClientIndex] : nullptr;
		const int32 FrameRow = Cell != nullptr ? RowInGridRow - Layout.LabelBandHeight - (Layout.CellHeight - Cell->Height) / 2 : -1;
		const bool bFrameRow = Cell != nullptr && FrameRow >= 0 && FrameRow < Cell->Height;
		// Black before Left and from Left + Width.
		const int32 Left = bFrameRow ? (Layout.CellWidth - Cell->Width) / 2 : Layout.CellWidth;
		const int32 Width = bFrameRow ? Cell->Width : 0;
		FColor* const CellRow = Scratch + Column * Layout.CellWidth;
		for (int32 X = 0; X < Left; ++X)
		{
			CellRow[X] = FColor::Black;
		}
		if (bFrameRow)
		{
			FMemory::Memcpy(CellRow + Left, Cell->Pixels + FrameRow * Cell->Width, static_cast<SIZE_T>(Width) * sizeof(FColor));
		}
		for (int32 X = Left + Width; X < Layout.CellWidth; ++X)
		{
			CellRow[X] = FColor::Black;
		}
	}
	return Scratch;
}

static bool SavePlayCheckBgraPng(IImageWrapperModule& ImageWrapperModule, const TArray<FColor>& Pixels, const int32 Width, const int32 Height,
	const FString& PngPath, FString& OutError)
{
	const TSharedPtr<IImageWrapper> Writer = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
	check(Writer.IsValid());
	if (!Writer->SetRaw(Pixels.GetData(), static_cast<int64>(Pixels.Num()) * 4, Width, Height, ERGBFormat::BGRA, 8))
	{
		OutError = FString::Printf(TEXT("could not encode the %dx%d image for %s"), Width, Height, *PngPath);
		return false;
	}
	if (!FFileHelper::SaveArrayToFile(Writer->GetCompressed(/*Quality=*/ 0), *PngPath))
	{
		OutError = FString::Printf(TEXT("could not write %s"), *PngPath);
		return false;
	}
	return true;
}

// <run>/cross_client_grid.png: a "CLIENT <N>" header over each column, then one row per grid moment. Each column is
// as wide as its client's tiles (every client keeps its own aspect at the shared tile height); a client with no
// tile for a row leaves that cell black.
static void ComposePlayCheckCrossClientGrid(const FPlayCheckCrossClientInput& Input, IImageWrapperModule& ImageWrapperModule,
	const std::atomic<bool>& bCancelRequested, PlayCheckTimecodeFont::FGlyphMissReport& GlyphMisses, FPlayCheckCrossClientRecord& Record)
{
	const double StartSeconds = FPlatformTime::Seconds();
	for (const FPlayCheckCrossClientInputClient& Client : Input.Clients)
	{
		Record.GridTileErrors.Append(Client.GridTileErrors);
	}
	// An abort that came before this task started (the waiter may then run it inline on the game thread)
	// composes nothing.
	if (bCancelRequested.load())
	{
		Record.GridStatus = TEXT("skipped:aborted");
		return;
	}
	if (Input.GridRowCount <= 0)
	{
		Record.GridStatus = FString::Printf(TEXT("skipped:%s"), *Input.GridSkipReason);
		return;
	}
	constexpr int32 HeaderScale = 2;
	const int32 HeaderHeight = (PlayCheckTimecodeFont::GlyphHeight + 3) * HeaderScale;
	TArray<int32> ColumnOrigins;
	TArray<int32> ColumnWidths;
	int64 GridWidth = 0;
	for (const FPlayCheckCrossClientInputClient& Client : Input.Clients)
	{
		int32 ColumnWidth = 0;
		for (const FPlayCheckGridTile& Tile : Client.GridTiles)
		{
			ColumnWidth = FMath::Max(ColumnWidth, Tile.Width);
		}
		if (ColumnWidth == 0)
		{
			ColumnWidth = Input.TileHeight;
		}
		const FString Header = FString::Printf(TEXT("CLIENT %d"), Client.Number);
		ColumnWidth = FMath::Max(ColumnWidth, Header.Len() * (PlayCheckTimecodeFont::GlyphWidth + 1) * HeaderScale + 2 * HeaderScale);
		ColumnOrigins.Add(static_cast<int32>(GridWidth));
		ColumnWidths.Add(ColumnWidth);
		GridWidth += ColumnWidth;
	}
	const int64 GridHeight = HeaderHeight + static_cast<int64>(Input.GridRowCount) * Input.TileHeight;
	if (GridWidth * GridHeight > MAX_int32 / 4)
	{
		Record.GridStatus = TEXT("failed");
		Record.GridError = FString::Printf(TEXT("a %lldx%lld grid is more than one image buffer can hold; lower overview_tile_height or overview_tiles"),
			GridWidth, GridHeight);
		return;
	}

	const int32 GridPixelWidth = static_cast<int32>(GridWidth);
	const int32 GridPixelHeight = static_cast<int32>(GridHeight);
	TArray<FColor> GridPixels;
	GridPixels.Init(FColor::Black, GridPixelWidth * GridPixelHeight);
	for (int32 ClientIndex = 0; ClientIndex < Input.Clients.Num(); ++ClientIndex)
	{
		const FPlayCheckCrossClientInputClient& Client = Input.Clients[ClientIndex];
		const FString Header = FString::Printf(TEXT("CLIENT %d"), Client.Number);
		PlayCheckTimecodeFont::AccumulateGlyphMisses(GlyphMisses, PlayCheckTimecodeFont::DrawText(GridPixels, GridPixelWidth,
			GridPixelHeight, ColumnOrigins[ClientIndex] + HeaderScale, 0, Header, HeaderScale, Input.GlyphAtlas.Get()), Header);
		for (int32 RowIndex = 0; RowIndex < Input.GridRowCount && RowIndex < Client.GridTiles.Num(); ++RowIndex)
		{
			const FPlayCheckGridTile& Tile = Client.GridTiles[RowIndex];
			if (Tile.Pixels.IsEmpty())
			{
				continue;
			}
			// Labelled on a copy, so the label is drawn at the tile's own scale and clipped to the tile.
			TArray<FColor> TilePixels = Tile.Pixels;
			const int32 LabelScale = FMath::Clamp(Tile.Width / 140, 1, 4);
			const FString& Label = Client.GridTileLabels[RowIndex];
			PlayCheckTimecodeFont::AccumulateGlyphMisses(GlyphMisses, PlayCheckTimecodeFont::DrawText(
				TilePixels, Tile.Width, Tile.Height, LabelScale, LabelScale, Label, LabelScale, Input.GlyphAtlas.Get()), Label);
			const int32 CopyWidth = FMath::Min(Tile.Width, ColumnWidths[ClientIndex]);
			const int32 CopyHeight = FMath::Min(Tile.Height, Input.TileHeight);
			const int32 TileOriginY = HeaderHeight + RowIndex * Input.TileHeight;
			for (int32 PixelRow = 0; PixelRow < CopyHeight; ++PixelRow)
			{
				FMemory::Memcpy(&GridPixels[(TileOriginY + PixelRow) * GridPixelWidth + ColumnOrigins[ClientIndex]], &TilePixels[PixelRow * Tile.Width],
					static_cast<SIZE_T>(CopyWidth) * sizeof(FColor));
			}
		}
	}

	FString SaveError;
	if (!SavePlayCheckBgraPng(ImageWrapperModule, GridPixels, GridPixelWidth, GridPixelHeight,
		Input.RunDirectory / PlayCheckCrossClientGridFilename, SaveError))
	{
		Record.GridStatus = TEXT("failed");
		Record.GridError = SaveError;
		return;
	}
	Record.GridStatus = TEXT("ok");
	Record.GridFilename = PlayCheckCrossClientGridFilename;
	Record.GridWidth = GridPixelWidth;
	Record.GridHeight = GridPixelHeight;
	Record.GridSeconds = FPlatformTime::Seconds() - StartSeconds;
}

// Writes the combined record from an encode's outcome.
static void RecordPlayCheckCombinedOutcome(const FPlayCheckMp4EncodeOutcome& Outcome, FPlayCheckCrossClientRecord& Record)
{
	Record.CombinedMp4Status = Outcome.bSuccess ? TEXT("ok") : (Outcome.bCancelled ? TEXT("aborted") : TEXT("failed"));
	Record.CombinedMp4Error = Outcome.bSuccess ? FString() : Outcome.Error;
	Record.CombinedWidth = Outcome.EncodedWidth;
	Record.CombinedHeight = Outcome.EncodedHeight;
	Record.CombinedFrameCount = Outcome.FramesWritten;
	Record.CombinedSeconds = Outcome.Seconds;
}

// <run>/combined.mp4 from a Fixed or Dilation run's frames: one canvas per engine_frame any client delivered, in
// ascending order. A client with no frame at an engine_frame (its viewport did not draw it) holds its previous
// frame, black before its first, and the cell is counted as held.
static void EncodePlayCheckCombinedFromFrames(const FPlayCheckCrossClientInput& Input, IImageWrapperModule& ImageWrapperModule,
	const std::atomic<bool>& bCancelRequested, PlayCheckTimecodeFont::FGlyphMissReport& GlyphMisses, FPlayCheckCrossClientRecord& Record)
{
	Record.CombinedMp4Filename = PlayCheckCombinedMp4Filename;
	if (bCancelRequested.load())
	{
		Record.CombinedMp4Status = TEXT("aborted");
		Record.CombinedMp4Error = TEXT("the run was aborted before combined.mp4 began");
		return;
	}
	TArray<int64> EngineFrames;
	FIntPoint LargestFrameSize = FIntPoint::ZeroValue;
	TArray<int32> PlayerNumbers;
	for (const FPlayCheckCrossClientInputClient& Client : Input.Clients)
	{
		PlayerNumbers.Add(Client.Number);
		if (Client.FramePathsByEngineFrame.IsEmpty())
		{
			Record.CombinedMissingPlayers.Add(Client.Number);
		}
		for (const TPair<int64, FString>& FramePath : Client.FramePathsByEngineFrame)
		{
			EngineFrames.Add(FramePath.Key);
		}
		LargestFrameSize.X = FMath::Max(LargestFrameSize.X, Client.FrameSize.X);
		LargestFrameSize.Y = FMath::Max(LargestFrameSize.Y, Client.FrameSize.Y);
	}
	EngineFrames.Sort();
	EngineFrames.SetNum(Algo::Unique(EngineFrames));
	if (EngineFrames.IsEmpty() || LargestFrameSize.X <= 0 || LargestFrameSize.Y <= 0)
	{
		Record.CombinedMp4Status = TEXT("skipped:no_frames");
		return;
	}

	FPlayCheckCombinedLayout Layout;
	FString LayoutError;
	if (!MakePlayCheckCombinedLayout(Input.Clients.Num(), LargestFrameSize, Layout, LayoutError))
	{
		Record.CombinedMp4Status = TEXT("failed");
		Record.CombinedMp4Error = LayoutError;
		return;
	}
	Record.CombinedColumns = Layout.Columns;
	Record.CombinedRows = Layout.Rows;

	TArray<int32> Cursors;
	Cursors.Init(0, Input.Clients.Num());
	// Each client's latest decoded frame, which its cell shows.
	TArray<TArray<FColor>> ShownPixels;
	ShownPixels.SetNum(Input.Clients.Num());
	TArray<FPlayCheckCombinedCell> Cells;
	Cells.SetNum(Input.Clients.Num());
	const TArray<TArray<FColor>> LabelBands = DrawPlayCheckCombinedLabels(Layout, PlayerNumbers, Input.GlyphAtlas.Get(), GlyphMisses);
	int32 HeldTiles = 0;
	const auto ProduceFrame = [&Input, &EngineFrames, &Layout, &PlayerNumbers, &Cursors, &ShownPixels, &Cells, &HeldTiles, &ImageWrapperModule](
		const int32 FrameIndex, FString& OutError) -> bool
	{
		const int64 EngineFrame = EngineFrames[FrameIndex];
		TArray<FString> PathsToDecode;
		PathsToDecode.SetNum(Input.Clients.Num());
		for (int32 ClientIndex = 0; ClientIndex < Input.Clients.Num(); ++ClientIndex)
		{
			const TArray<TPair<int64, FString>>& FramePaths = Input.Clients[ClientIndex].FramePathsByEngineFrame;
			int32& Cursor = Cursors[ClientIndex];
			while (Cursor < FramePaths.Num() && FramePaths[Cursor].Key < EngineFrame)
			{
				++Cursor;
			}
			if (Cursor < FramePaths.Num() && FramePaths[Cursor].Key == EngineFrame)
			{
				PathsToDecode[ClientIndex] = FramePaths[Cursor].Value;
				++Cursor;
			}
			else
			{
				++HeldTiles;
			}
		}
		TArray<FString> DecodeErrors;
		DecodeErrors.SetNum(Input.Clients.Num());
		ParallelFor(TEXT("PlayCheckCombinedFrame"), Input.Clients.Num(), 1,
			[&PathsToDecode, &DecodeErrors, &ShownPixels, &Cells, &Layout, &ImageWrapperModule](const int32 ClientIndex)
			{
				if (PathsToDecode[ClientIndex].IsEmpty())
				{
					return;
				}
				int32 FrameWidth = 0;
				int32 FrameHeight = 0;
				if (DecodePlayCheckPngToBgra(ImageWrapperModule, PathsToDecode[ClientIndex], ShownPixels[ClientIndex], FrameWidth, FrameHeight, DecodeErrors[ClientIndex]))
				{
					FitPlayCheckFrameIntoCell(ShownPixels[ClientIndex], FrameWidth, FrameHeight, Layout.CellWidth, Layout.CellHeight, Cells[ClientIndex]);
				}
			},
			EParallelForFlags::BackgroundPriority);
		for (int32 ClientIndex = 0; ClientIndex < Input.Clients.Num(); ++ClientIndex)
		{
			if (!DecodeErrors[ClientIndex].IsEmpty())
			{
				OutError = FString::Printf(TEXT("player %d: %s"), PlayerNumbers[ClientIndex], *DecodeErrors[ClientIndex]);
				return false;
			}
		}
		return true;
	};
	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameRowsSequence(
		FPaths::ConvertRelativePathToFull(Input.RunDirectory / PlayCheckCombinedMp4Filename), EngineFrames.Num(), Input.Fps,
		PlayCheckMp4KeyframeIntervalFrames, Layout.CanvasWidth, Layout.CanvasHeight, ProduceFrame,
		[&Layout, &LabelBands, &Cells](const int32 Row, FColor* const Scratch) { return GetPlayCheckCombinedRow(Layout, LabelBands, Cells, Row, Scratch); },
		bCancelRequested);
	RecordPlayCheckCombinedOutcome(Outcome, Record);
	Record.CombinedHeldTiles = HeldTiles;
}

// One client's NVENC mp4 being read for the realtime combined.mp4: one decoded frame held ahead, placed on the
// run's wall-clock timeline.
struct FPlayCheckCombinedStream
{
	FPlayCheckMp4Decoder Decoder;
	// Timeline seconds of the mp4's presentation time 0; the timeline starts at the earliest client's first frame.
	double TimelineOffsetSeconds = 0.0;
	TArray<FColor> NextPixels;
	// The latest frame at or before the output frame being produced; only it is fitted into the client's cell.
	TArray<FColor> ShownPixels;
	double NextTimelineSeconds = 0.0;
	bool bHasNext = false;
};

// <run>/combined.mp4 from a Realtime run's per-client NVENC mp4s, decoded through Media Foundation on this worker
// and re-tiled on the wall clock: each client's mp4 starts at its first sample's wall clock, offset from the
// earliest client's, and every output frame from the earliest first frame to the latest last frame shows each
// client's latest frame at or before that moment (black before its first; a client with no mp4 stays black). The
// decoders, like the encoder, live and die on this one thread.
static void EncodePlayCheckCombinedFromMp4s(const FPlayCheckCrossClientInput& Input, const std::atomic<bool>& bCancelRequested,
	PlayCheckTimecodeFont::FGlyphMissReport& GlyphMisses, FPlayCheckCrossClientRecord& Record)
{
	Record.CombinedMp4Filename = PlayCheckCombinedMp4Filename;
	if (bCancelRequested.load())
	{
		Record.CombinedMp4Status = TEXT("aborted");
		Record.CombinedMp4Error = TEXT("the run was aborted before combined.mp4 began");
		return;
	}
	double EarliestFirstFrameWallClock = MAX_dbl;
	for (const FPlayCheckCrossClientInputClient& Client : Input.Clients)
	{
		if (!Client.Mp4Path.IsEmpty() && Client.FirstFrameWallClock >= 0.0)
		{
			EarliestFirstFrameWallClock = FMath::Min(EarliestFirstFrameWallClock, Client.FirstFrameWallClock);
		}
	}
	if (EarliestFirstFrameWallClock == MAX_dbl)
	{
		Record.CombinedMp4Status = TEXT("skipped:no_client_mp4");
		return;
	}

	TArray<TUniquePtr<FPlayCheckCombinedStream>> StreamsByClient;
	StreamsByClient.SetNum(Input.Clients.Num());
	TArray<int32> PlayerNumbers;
	FIntPoint LargestFrameSize = FIntPoint::ZeroValue;
	double TimelineEndSeconds = 0.0;
	for (int32 ClientIndex = 0; ClientIndex < Input.Clients.Num(); ++ClientIndex)
	{
		const FPlayCheckCrossClientInputClient& Client = Input.Clients[ClientIndex];
		PlayerNumbers.Add(Client.Number);
		if (Client.Mp4Path.IsEmpty() || Client.FirstFrameWallClock < 0.0)
		{
			Record.CombinedMissingPlayers.Add(Client.Number);
			continue;
		}
		TUniquePtr<FPlayCheckCombinedStream> Stream = MakeUnique<FPlayCheckCombinedStream>();
		FString DecodeError;
		double FirstPresentationSeconds = 0.0;
		bool bEndOfStream = false;
		if (!Stream->Decoder.Open(Client.Mp4Path, DecodeError)
			|| !Stream->Decoder.ReadNextFrame(Stream->NextPixels, FirstPresentationSeconds, bEndOfStream, DecodeError) || bEndOfStream)
		{
			Record.CombinedMp4Status = TEXT("failed");
			Record.CombinedMp4Error = FString::Printf(TEXT("player %d: %s"), Client.Number,
				bEndOfStream ? *FString::Printf(TEXT("%s holds no frame"), *Client.Mp4Path) : *DecodeError);
			return;
		}
		Stream->TimelineOffsetSeconds = (Client.FirstFrameWallClock - EarliestFirstFrameWallClock) - FirstPresentationSeconds;
		Stream->NextTimelineSeconds = Stream->TimelineOffsetSeconds + FirstPresentationSeconds;
		Stream->bHasNext = true;
		LargestFrameSize.X = FMath::Max(LargestFrameSize.X, Stream->Decoder.GetWidth());
		LargestFrameSize.Y = FMath::Max(LargestFrameSize.Y, Stream->Decoder.GetHeight());
		TimelineEndSeconds = FMath::Max(TimelineEndSeconds, Stream->TimelineOffsetSeconds
			+ FMath::Max(Stream->Decoder.GetDurationSeconds(), FirstPresentationSeconds + 1.0 / Input.Fps));
		StreamsByClient[ClientIndex] = MoveTemp(Stream);
	}

	FPlayCheckCombinedLayout Layout;
	FString LayoutError;
	if (!MakePlayCheckCombinedLayout(Input.Clients.Num(), LargestFrameSize, Layout, LayoutError))
	{
		Record.CombinedMp4Status = TEXT("failed");
		Record.CombinedMp4Error = LayoutError;
		return;
	}
	Record.CombinedColumns = Layout.Columns;
	Record.CombinedRows = Layout.Rows;
	TArray<FPlayCheckCombinedCell> Cells;
	Cells.SetNum(Input.Clients.Num());
	const TArray<TArray<FColor>> LabelBands = DrawPlayCheckCombinedLabels(Layout, PlayerNumbers, Input.GlyphAtlas.Get(), GlyphMisses);

	const int32 FrameCount = FMath::Max(1, FMath::RoundToInt32(TimelineEndSeconds * Input.Fps));
	int32 HeldTiles = 0;
	const auto ProduceFrame = [&Input, &StreamsByClient, &Cells, &Layout, &PlayerNumbers, &HeldTiles](const int32 FrameIndex, FString& OutError) -> bool
	{
		// Half a frame of slack, so the wall-clock jitter of a frame fed on time does not push it to the next output frame.
		const double ShowUpToSeconds = (FrameIndex + 0.5) / Input.Fps;
		for (int32 ClientIndex = 0; ClientIndex < StreamsByClient.Num(); ++ClientIndex)
		{
			FPlayCheckCombinedStream* const Stream = StreamsByClient[ClientIndex].Get();
			bool bNewFrame = false;
			while (Stream != nullptr && Stream->bHasNext && Stream->NextTimelineSeconds <= ShowUpToSeconds)
			{
				Swap(Stream->ShownPixels, Stream->NextPixels);
				bNewFrame = true;
				double PresentationSeconds = 0.0;
				bool bEndOfStream = false;
				FString DecodeError;
				if (!Stream->Decoder.ReadNextFrame(Stream->NextPixels, PresentationSeconds, bEndOfStream, DecodeError))
				{
					OutError = FString::Printf(TEXT("player %d: %s"), PlayerNumbers[ClientIndex], *DecodeError);
					return false;
				}
				Stream->bHasNext = !bEndOfStream;
				Stream->NextTimelineSeconds = Stream->TimelineOffsetSeconds + PresentationSeconds;
			}
			if (bNewFrame)
			{
				FitPlayCheckFrameIntoCell(Stream->ShownPixels, Stream->Decoder.GetWidth(), Stream->Decoder.GetHeight(),
					Layout.CellWidth, Layout.CellHeight, Cells[ClientIndex]);
			}
			else
			{
				++HeldTiles;
			}
		}
		return true;
	};
	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameRowsSequence(
		FPaths::ConvertRelativePathToFull(Input.RunDirectory / PlayCheckCombinedMp4Filename), FrameCount, Input.Fps,
		PlayCheckMp4KeyframeIntervalFrames, Layout.CanvasWidth, Layout.CanvasHeight, ProduceFrame,
		[&Layout, &LabelBands, &Cells](const int32 Row, FColor* const Scratch) { return GetPlayCheckCombinedRow(Layout, LabelBands, Cells, Row, Scratch); },
		bCancelRequested);
	RecordPlayCheckCombinedOutcome(Outcome, Record);
	Record.CombinedHeldTiles = HeldTiles;
}

#if WITH_DEV_AUTOMATION_TESTS
FPlayCheckCrossClientRecord FPlayCheckBurstManager::EncodeCombinedFromMp4sForTest(const FString& RunDirectory,
	const TArray<TPair<int32, FString>>& PlayerMp4Paths, const int32 Fps)
{
	FPlayCheckCrossClientInput Input;
	Input.RunDirectory = RunDirectory;
	Input.Fps = Fps;
	Input.bRealtime = true;
	for (const TPair<int32, FString>& PlayerMp4Path : PlayerMp4Paths)
	{
		FPlayCheckCrossClientInputClient& Client = Input.Clients.AddDefaulted_GetRef();
		Client.Number = PlayerMp4Path.Key;
		Client.Mp4Path = PlayerMp4Path.Value;
		Client.FirstFrameWallClock = PlayerMp4Path.Value.IsEmpty() ? -1.0 : 0.0;
	}
	const auto Encode = [Input = MoveTemp(Input)]()
	{
		const std::atomic<bool> bCancelRequested(false);
		PlayCheckTimecodeFont::FGlyphMissReport GlyphMisses;
		FPlayCheckCrossClientRecord Record;
		EncodePlayCheckCombinedFromMp4s(Input, bCancelRequested, GlyphMisses, Record);
		return Record;
	};
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return Encode();
	}
	// On a worker, as the run's own stage is: Media Foundation needs the multithreaded apartment. Waited on through an
	// event, since TTask::Wait may run the task inline on this thread.
	const FSharedEventRef EncodeFinished;
	UE::Tasks::TTask<FPlayCheckCrossClientRecord> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Encode, EncodeFinished]()
		{
			FPlayCheckCrossClientRecord Record = Encode();
			EncodeFinished->Trigger();
			return Record;
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	EncodeFinished->Wait();
	return Task.GetResult();
}

int32 FPlayCheckBurstManager::DeliverDueFramesForTest(const FIntPoint Size,
	const TFunctionRef<void(const FString& FrameFilename, TArray<FColor>& OutPixels)> MakePixels)
{
	check(IsInGameThread());
	check(!ActiveOptions.bRealtime && !bBackfillRun);
	int32 Delivered = 0;
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.PendingFrameFilename.IsEmpty())
		{
			continue;
		}
		const FString FrameFilename = MoveTemp(FilmedClient.PendingFrameFilename);
		FilmedClient.PendingFrameFilename.Reset();
		FilmedClient.CapturedFrameTimingsByFilename.Add(FrameFilename, TPair<double, int32>(-1.0, -1));
		FilmedClient.CapturedFrameWallClockByFilename.Add(FrameFilename, FPlatformTime::Seconds());
		FilmedClient.FrameSize = Size;
		FilmedClient.FrameSource = PlayCheckFrameSourceRenderTarget;
		TArray<FColor> Pixels;
		MakePixels(FrameFilename, Pixels);
		if (bGpuRecorderRun)
		{
			// The test's world has no viewport for Begin to start a recorder on: one fed from here takes its place.
			if (!FilmedClient.Recorder.IsValid())
			{
				FPlayCheckRealtimeRecordOptions RecorderOptions;
				RecorderOptions.RecordFps = RecorderFps;
				RecorderOptions.bSampleStills = false;
				FilmedClient.Recorder = MakeUnique<FPlayCheckRealtimeRecorder>();
				FilmedClient.Recorder->StartPacedForTest(FilmedClient.OutputDirectory, ActiveTag, ActiveRunTimestamp, RecorderOptions);
			}
			// One engine frame spans the whole test, so each frame is given one of its own, with the readings its draw takes.
			const int64 FrameEngineFrame = PendingFrameNumber + 1;
			APlayerController* ViewingController = nullptr;
			FilmedClient.RealtimeReadingsByEngineFrame.Add(FrameEngineFrame, UE::PlayCheck::ReadFrameReadings(FilmedClient.Player.World.Get(), ViewingController));
			FilmedClient.RealtimeStillEngineFrameByFilename.Add(FrameFilename, FrameEngineFrame);
			FPlayCheckPacedFrame Frame{ .Key = FrameFilename, .TimeHns = PendingFrameTimeHns, .EngineFrame = static_cast<uint64>(FrameEngineFrame),
				.bStill = ActiveOptions.Stills == EPlayCheckBurstStills::Auto && PendingFrameNumber % FMath::Max(1, ActiveOptions.SampleEveryEncodedFrames) == 0 };
			FilmedClient.Recorder->FilmCpuFrameForTest(MoveTemp(Frame), Size, Pixels);
			++Delivered;
			continue;
		}
		QueueFramePngWrite(FilmedClient, FrameFilename, Size, static_cast<int64>(Pixels.Num()) * sizeof(FColor),
			[Pixels = MoveTemp(Pixels)](TArray<FColor>& OutPixels) mutable
			{
				OutPixels = MoveTemp(Pixels);
				return true;
			});
		++Delivered;
	}
	return Delivered;
}
#endif

static FPlayCheckCrossClientRecord RunPlayCheckCrossClientStage(const FPlayCheckCrossClientInput& Input, IImageWrapperModule& ImageWrapperModule,
	const std::atomic<bool>& bCancelRequested)
{
	FPlayCheckCrossClientRecord Record;
	PlayCheckTimecodeFont::FGlyphMissReport GlyphMisses;
	ComposePlayCheckCrossClientGrid(Input, ImageWrapperModule, bCancelRequested, GlyphMisses, Record);
	if (Input.bRealtime)
	{
		EncodePlayCheckCombinedFromMp4s(Input, bCancelRequested, GlyphMisses, Record);
	}
	else
	{
		EncodePlayCheckCombinedFromFrames(Input, ImageWrapperModule, bCancelRequested, GlyphMisses, Record);
	}
	PlayCheckTimecodeFont::ReportGlyphMisses(GlyphMisses, TEXT("the cross-client grid and combined labels"));
	return Record;
}

void FPlayCheckBurstManager::LaunchMp4Stills()
{
	check(IsInGameThread());
	check(!Mp4StillsWrite.IsValid() && !SheetCompose.IsValid());
	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	IImageWrapperModule* const ImageWrapperModule =
		&FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	Mp4StillsError.Reset();
	Mp4StillsWrite = MakeUnique<FPlayCheckMp4StillsInFlight>();
	Mp4StillsWrite->Mp4Path = FilmedClient.OutputDirectory / FString::Printf(TEXT("%s.mp4"), *ActiveTag);
	TArray<int32> Frames;
	Frames.Reserve(FilmedClient.Mp4Stills.Num());
	Mp4StillsWrite->Paths.Reserve(FilmedClient.Mp4Stills.Num());
	for (const FPlayCheckMp4Still& Still : FilmedClient.Mp4Stills)
	{
		Frames.Add(Still.Mp4Frame);
		Mp4StillsWrite->Paths.Add(FilmedClient.OutputDirectory / Still.Filename);
	}
	// The mp4 holds an odd-sided capture padded to even sides; its stills come back at the capture's size.
	const FIntPoint PictureSize = FilmedClient.CaptureFrameSize != FIntPoint::ZeroValue ? FilmedClient.CaptureFrameSize : FilmedClient.FrameSize;
	Mp4StillsWrite->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[ImageWrapperModule, Mp4Path = Mp4StillsWrite->Mp4Path, Frames = MoveTemp(Frames), Paths = Mp4StillsWrite->Paths, PictureSize,
			bCancel = Mp4StillsWrite->bCancelRequested]()
		{
			return WritePlayCheckMp4Stills(Mp4Path, Frames, Paths, PictureSize, *ImageWrapperModule, bCancel.Get());
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::LaunchMp4Stills: writing %d still(s) from %ls on a worker task (token %llu)",
		Mp4StillsWrite->Paths.Num(), *Mp4StillsWrite->Mp4Path, ActiveRunToken);
}

bool FPlayCheckBurstManager::CollectMp4Stills()
{
	check(IsInGameThread());
	check(Mp4StillsWrite.IsValid() && Mp4StillsWrite->Task.IsCompleted());
	const TUniquePtr<FPlayCheckMp4StillsInFlight> Write = MoveTemp(Mp4StillsWrite);
	const FPlayCheckMp4StillsOutcome Outcome = Write->Task.GetResult();
	FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	const int32 StillCount = Write->Paths.Num();
	check(StillCount == FilmedClient.Mp4Stills.Num());

	if (Outcome.Pngs.bCancelled)
	{
		// Only an abort cancels, and it forgets the rows: no manifest lists what the pass had written.
		const int32 DeletedCount = PlayCheckBurstManagerPrivate::DeleteFiles(Write->Paths);
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: stills from %ls were stopped at still %d of %d; deleted the %d written (token %llu)",
			*Write->Mp4Path, Outcome.Pngs.FirstNotReached, StillCount, DeletedCount, ActiveRunToken);
		return false;
	}

	// Each still that has no PNG, by its place in Mp4Stills, with the reason its frame is listed missing under.
	struct FLostStill
	{
		int32 Index = INDEX_NONE;
		const TCHAR* Reason = nullptr;
		const FString* Detail = nullptr;
	};
	TArray<FLostStill> Lost;
	if (!Outcome.OpenError.IsEmpty())
	{
		for (int32 StillIndex = 0; StillIndex < StillCount; ++StillIndex)
		{
			Lost.Add({ StillIndex, TEXT("mp4_decode_failed"), &Outcome.OpenError });
		}
	}
	for (const int32 StillIndex : Outcome.Pngs.NotDecoded)
	{
		Lost.Add({ StillIndex, TEXT("mp4_decode_failed"), &Outcome.Pngs.DecodeError });
	}
	for (const int32 StillIndex : Outcome.Pngs.NotWritten)
	{
		Lost.Add({ StillIndex, TEXT("png_write_failed"), &Outcome.Pngs.WriteError });
	}
	Lost.Sort([](const FLostStill& Left, const FLostStill& Right) { return Left.Index < Right.Index; });
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: wrote %d of %d still(s) from %ls at %dx%d in %.2f s -- %.2f s decoding, %.2f s waiting on PNG writes; %d frames decoded, %d seeks of which %d refused, %d restarts (token %llu)",
		StillCount - Lost.Num(), StillCount, *Write->Mp4Path, Outcome.FrameSize.X, Outcome.FrameSize.Y, Outcome.Seconds, Outcome.Pngs.DecodeSeconds,
		Outcome.Pngs.WriteWaitSeconds, Outcome.Stats.FramesDecoded, Outcome.Stats.Seeks, Outcome.Stats.SeeksRefused, Outcome.Stats.Restarts, ActiveRunToken);
	if (Outcome.FrameSize != FIntPoint::ZeroValue)
	{
		// What the frames were captured at is kept: a recording the encoder scaled down gives smaller stills.
		if (FilmedClient.CaptureFrameSize == FIntPoint::ZeroValue && !bBackfillRun && !ActiveOptions.bRealtime)
		{
			FilmedClient.CaptureFrameSize = FilmedClient.FrameSize;
		}
		FilmedClient.FrameSize = Outcome.FrameSize;
	}
	FilmedClient.bMp4StillsWritten = true;
	if (Lost.IsEmpty())
	{
		return true;
	}

	Mp4StillsError = FString::Printf(TEXT("%d of %d stills could not be written from %s: %s"), Lost.Num(), StillCount, *Write->Mp4Path, **Lost[0].Detail);
	if (bBackfillRun)
	{
		return false;
	}
	// As a frame lost while filming: listed missing with its reason, and the run goes on with the stills it has.
	TSet<FString> LostFilenames;
	LostFilenames.Reserve(Lost.Num());
	for (const FLostStill& Still : Lost)
	{
		const FString& Filename = FilmedClient.Mp4Stills[Still.Index].Filename;
		NoteLostFrame(FilmedClient, Filename, Still.Reason, *Still.Detail);
		LostFilenames.Add(Filename);
	}
	FilmedClient.CapturedFrameFilenames.RemoveAll([&LostFilenames](const FString& Filename) { return LostFilenames.Contains(Filename); });
	FilmedClient.DeliveredFrameCount = FMath::Min(FilmedClient.DeliveredFrameCount, FilmedClient.CapturedFrameFilenames.Num());
	UE_LOGF(LogPlayCheck, Warning,
		"FPlayCheckBurstManager: %ls -- they are listed in manifest.json missing_frames, the first as %ls (token %llu)",
		*Mp4StillsError, *FilmedClient.EarliestLostFrame, ActiveRunToken);
	return true;
}

bool FPlayCheckBurstManager::TakesRealtimeStillsFromMp4(const EPlayCheckBurstStills Stills)
{
	return Stills == EPlayCheckBurstStills::Sheets
		|| (Stills == EPlayCheckBurstStills::Auto && CVarPlayCheckStillsFromMp4.GetValueOnGameThread() != 0);
}

void FPlayCheckBurstManager::ListRealtimeStillsFromMp4(FPlayCheckFilmedClient& FilmedClient, const FString& Tag, const FString& RunTimestamp,
	const int32 SampleEveryEncodedFrames)
{
	const int32 Stride = FMath::Max(1, SampleEveryEncodedFrames);
	FilmedClient.CapturedFrameFilenames.Reset();
	FilmedClient.Mp4Stills.Reset();
	for (int32 Mp4FrameIndex = 0; Mp4FrameIndex < FilmedClient.RealtimeMp4Frames.Num(); Mp4FrameIndex += Stride)
	{
		const FPlayCheckMp4Frame& Mp4Frame = FilmedClient.RealtimeMp4Frames[Mp4FrameIndex];
		FPlayCheckMp4Still& Still = FilmedClient.Mp4Stills.AddDefaulted_GetRef();
		Still.Mp4Frame = Mp4FrameIndex;
		Still.Filename = FString::Printf(TEXT("%s_%s_frame_%04d.png"), *Tag, *RunTimestamp, Mp4FrameIndex / Stride);
		FilmedClient.CapturedFrameFilenames.Add(Still.Filename);
		if (Mp4Frame.WallClockSeconds >= 0.0)
		{
			FilmedClient.CapturedFrameWallClockByFilename.Add(Still.Filename, Mp4Frame.WallClockSeconds);
		}
		if (Mp4Frame.EngineFrame >= 0)
		{
			FilmedClient.RealtimeStillEngineFrameByFilename.Add(Still.Filename, Mp4Frame.EngineFrame);
		}
		if (Mp4Frame.Readings.IsSet())
		{
			const FPlayCheckFrameReadings& Readings = Mp4Frame.Readings.GetValue();
			FilmedClient.CapturedFrameTimingsByFilename.Add(Still.Filename, TPair<double, int32>(Readings.WorldElapsedTime, Readings.WorldTickCounter));
			FilmedClient.CapturedFrameEngineClockByFilename.Add(Still.Filename, Readings.EngineClock);
			if (Readings.Camera.IsSet())
			{
				FilmedClient.CapturedFrameCameraByFilename.Add(Still.Filename, Readings.Camera.GetValue());
			}
		}
	}
	FilmedClient.DeliveredFrameCount = FilmedClient.CapturedFrameFilenames.Num();
	FilmedClient.bStillsFromMp4 = true;
}

void FPlayCheckBurstManager::ForgetUnwrittenMp4Stills(FPlayCheckFilmedClient& FilmedClient)
{
	if (FilmedClient.Mp4Stills.IsEmpty() || FilmedClient.bMp4StillsWritten)
	{
		return;
	}
	TSet<FString> Forgotten;
	Forgotten.Reserve(FilmedClient.Mp4Stills.Num());
	for (const FPlayCheckMp4Still& Still : FilmedClient.Mp4Stills)
	{
		Forgotten.Add(Still.Filename);
	}
	FilmedClient.CapturedFrameFilenames.RemoveAll([&Forgotten](const FString& Filename) { return Forgotten.Contains(Filename); });
	FilmedClient.DeliveredFrameCount = FMath::Min(FilmedClient.DeliveredFrameCount, FilmedClient.CapturedFrameFilenames.Num());
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: the run ended before %d still(s) of player %d were written from its mp4; its manifest lists none of them (token %llu)",
		FilmedClient.Mp4Stills.Num(), FilmedClient.Player.Number, ActiveRunToken);
	FilmedClient.Mp4Stills.Reset();
	// A Realtime run asks for the frames its clients delivered, and these are no longer among them.
	if (ActiveOptions.bRealtime && !bBackfillRun)
	{
		RequestedFrameCount = 0;
		for (const FPlayCheckFilmedClient& Other : FilmedClients)
		{
			RequestedFrameCount = FMath::Max(RequestedFrameCount, Other.DeliveredFrameCount);
		}
	}
}

TArray<FString> FPlayCheckBurstManager::CollectFramePngsToDelete() const
{
	TArray<FString> Paths;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		// A recorder run that keeps no still wrote none.
		if (FilmedClient.bFramePngsDropped && !FilmedClient.bRecorderRows)
		{
			for (const FString& Filename : FilmedClient.CapturedFrameFilenames)
			{
				Paths.Add(FilmedClient.OutputDirectory / Filename);
			}
		}
		else if (FilmedClient.bMp4StillsUnlisted)
		{
			for (const FPlayCheckMp4Still& Still : FilmedClient.Mp4Stills)
			{
				Paths.Add(FilmedClient.OutputDirectory / Still.Filename);
			}
		}
	}
	return Paths;
}

void FPlayCheckBurstManager::PublishResult(FPlayCheckBurstResult&& Result, const EPlayCheckBurstState FinalState)
{
	check(IsInGameThread());
	check(!FrameDelete.IsValid());
	check(FinalState == EPlayCheckBurstState::Completed || FinalState == EPlayCheckBurstState::Failed);
	TArray<FString> Paths = CollectFramePngsToDelete();
	// An abort sets the result aside before it returns, so it deletes here; so does a process with no worker to wait for.
	if (Paths.IsEmpty() || bAbortingRun || !FPlatformProcess::SupportsMultithreading())
	{
		if (!Paths.IsEmpty())
		{
			const int32 DeletedCount = PlayCheckBurstManagerPrivate::DeleteFiles(Paths);
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: deleted %d of the %d frame PNG(s) no manifest lists (token %llu)", DeletedCount, Paths.Num(),
				ActiveRunToken);
		}
		PendingResult.Emplace(MoveTemp(Result));
		State = FinalState;
		return;
	}
	FrameDelete = MakeUnique<FPlayCheckFrameDeleteInFlight>();
	FrameDelete->Result = MoveTemp(Result);
	FrameDelete->FinalState = FinalState;
	FrameDelete->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Paths = MoveTemp(Paths), RunToken = ActiveRunToken]()
		{
			const int32 DeletedCount = PlayCheckBurstManagerPrivate::DeleteFiles(Paths);
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: deleted %d of the %d frame PNG(s) no manifest lists (token %llu)", DeletedCount, Paths.Num(),
				RunToken);
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
}

void FPlayCheckBurstManager::FinishFrameDelete()
{
	check(IsInGameThread());
	check(FrameDelete.IsValid() && FrameDelete->Task.IsCompleted());
	PendingResult.Emplace(MoveTemp(FrameDelete->Result));
	State = FrameDelete->FinalState;
	FrameDelete.Reset();
}

void FPlayCheckBurstManager::TakeInputRecords()
{
	check(!bBackfillRun);
	const FPlayCheckInputRecorder& Recorder = FPlayCheckModule::GetDriveManager().GetInputRecorder();
	int32 TakenCount = 0;
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.bInputRecordTaken)
		{
			continue;
		}
		FilmedClient.InputRecord = Recorder.CopyRecord(FilmedClient.Player.Number);
		FilmedClient.bInputRecordTaken = true;
		FilmedClient.InputFrames.Reset();
		++TakenCount;
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: token=%llu took player %d's input record: %d input(s), %d event(s), %d unregistered range(s), %d drive(s)",
			ActiveRunToken, FilmedClient.Player.Number, FilmedClient.InputRecord.Inputs.Num(), FilmedClient.InputRecord.Events.Num(),
			FilmedClient.InputRecord.Unregistered.Num(), FilmedClient.InputRecord.Drives.Num());
	}
	if (TakenCount > 0 && InputWindowLastEngineFrame == INDEX_NONE)
	{
		InputWindowLastEngineFrame = static_cast<int64>(GFrameCounter);
	}
}

void FPlayCheckBurstManager::EnterComposingSheets()
{
	// Every frame is in: the realtime recorders have stopped and the screenshot path's flush has settled.
	RestoreViewportSizes(TEXT("capture ended"));
	bLightingRecipeSuppressedAtEnd = UE::PlayCheck::LightingSettle::IsRecipeSuppressed();
	RecordNoFootageCauses();
	// Filming is over: the log summary closes here, before composing and encoding log anything of their own.
	FinishRunLog();
	State = EPlayCheckBurstState::ComposingSheets;
	TakeInputRecords();
	if (FilmedClients.Num() > 1)
	{
		ChooseCrossClientGridRows();
	}
}

void FPlayCheckBurstManager::ChooseCrossClientGridRows()
{
	check(FilmedClients.Num() > 1);
	CrossClientGridAlignment = ActiveOptions.bRealtime ? TEXT("wall_clock") : TEXT("engine_frame");
	CrossClientGridEngineFrames.Reset();
	CrossClientGridMomentsWallClock.Reset();
	CrossClientGridSkipReason.Reset();
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		FilmedClient.GridTileFilenames.Reset();
		FilmedClient.GridTileLabels.Reset();
		FilmedClient.GridTiles.Reset();
		FilmedClient.GridTileErrors.Reset();
	}
	if (ActiveOptions.OverviewTileCount <= 0)
	{
		CrossClientGridSkipReason = TEXT("overview_tiles_is_0");
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: token=%llu composes no cross-client grid -- overview_tiles=0 asks for no overview", ActiveRunToken);
		return;
	}
	if (ActiveOptions.Stills == EPlayCheckBurstStills::None)
	{
		CrossClientGridSkipReason = TEXT("stills_is_none");
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: token=%llu composes no cross-client grid -- stills=none asks for no sheet", ActiveRunToken);
		return;
	}
	if (ActiveOptions.bRealtime)
	{
		ChooseCrossClientGridMomentsWallClock();
		return;
	}

	// Each client's delivered frames in its manifest's frames[] order, by the engine_frame they were drawn on.
	TArray<TArray<FString>> SortedFilenamesByClient;
	TArray<TMap<int64, int32>> FrameIndexByEngineFrame;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		TArray<FString>& SortedFilenames = SortedFilenamesByClient.Add_GetRef(FilmedClient.CapturedFrameFilenames);
		SortCaptureFrameFilenames(SortedFilenames);
		TMap<int64, int32>& FrameIndices = FrameIndexByEngineFrame.AddDefaulted_GetRef();
		for (int32 FrameIndex = 0; FrameIndex < SortedFilenames.Num(); ++FrameIndex)
		{
			const FPlayCheckFrameEngineClock* const EngineClock = FilmedClient.CapturedFrameEngineClockByFilename.Find(SortedFilenames[FrameIndex]);
			if (EngineClock != nullptr && EngineClock->EngineFrame >= 0)
			{
				FrameIndices.Add(EngineClock->EngineFrame, FrameIndex);
			}
		}
	}
	TArray<int64> SharedEngineFrames;
	for (const TPair<int64, int32>& Entry : FrameIndexByEngineFrame[0])
	{
		if (Algo::AllOf(FrameIndexByEngineFrame, [&Entry](const TMap<int64, int32>& FrameIndices) { return FrameIndices.Contains(Entry.Key); }))
		{
			SharedEngineFrames.Add(Entry.Key);
		}
	}
	SharedEngineFrames.Sort();
	if (SharedEngineFrames.IsEmpty())
	{
		CrossClientGridSkipReason = TEXT("no_engine_frame_delivered_by_every_client");
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: token=%llu composes no cross-client grid -- no engine_frame was delivered by all %d filmed clients",
			ActiveRunToken, FilmedClients.Num());
		return;
	}

	int32 Stride = 0;
	for (const int32 SharedIndex : ChoosePlayCheckStridedIndices(SharedEngineFrames.Num(), ActiveOptions.OverviewTileCount, Stride))
	{
		CrossClientGridEngineFrames.Add(SharedEngineFrames[SharedIndex]);
	}
	for (int32 ClientIndex = 0; ClientIndex < FilmedClients.Num(); ++ClientIndex)
	{
		FPlayCheckFilmedClient& FilmedClient = FilmedClients[ClientIndex];
		for (const int64 EngineFrame : CrossClientGridEngineFrames)
		{
			const int32 FrameIndex = FrameIndexByEngineFrame[ClientIndex].FindChecked(EngineFrame);
			FilmedClient.GridTileFilenames.Add(SortedFilenamesByClient[ClientIndex][FrameIndex]);
			FilmedClient.GridTileLabels.Add(FString::Printf(TEXT("C%d F%04d"), FilmedClient.Player.Number, FrameIndex));
		}
	}
	TArray<FString> EngineFrameTexts;
	for (const int64 EngineFrame : CrossClientGridEngineFrames)
	{
		EngineFrameTexts.Add(FString::Printf(TEXT("%lld"), EngineFrame));
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: token=%llu cross-client grid rows -- %d of the %d engine_frames every client delivered (stride %d): %ls",
		ActiveRunToken, CrossClientGridEngineFrames.Num(), SharedEngineFrames.Num(), Stride, *FString::Join(EngineFrameTexts, TEXT(", ")));
}

void FPlayCheckBurstManager::CutCrossClientGridTiles(IImageWrapperModule& ImageWrapperModule, IPlayCheckFrameSource* const Mp4Frames)
{
	FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	const int32 TileHeight = FMath::Max(1, ActiveOptions.OverviewTileHeight);
	FilmedClient.GridTiles.Reset();
	FilmedClient.GridTiles.SetNum(FilmedClient.GridTileFilenames.Num());
	int32 CutCount = 0;
	for (int32 RowIndex = 0; RowIndex < FilmedClient.GridTileFilenames.Num(); ++RowIndex)
	{
		const FString& Filename = FilmedClient.GridTileFilenames[RowIndex];
		if (Filename.IsEmpty())
		{
			continue;
		}
		TArray<FColor> FramePixels;
		int32 FrameWidth = 0;
		int32 FrameHeight = 0;
		FString DecodeError;
		if (!LoadPlayCheckComposeFrame(ImageWrapperModule, Mp4Frames, FilmedClient, Filename, FramePixels, FrameWidth, FrameHeight, DecodeError))
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: player %d's cross-client grid tile %d is left black -- %ls",
				FilmedClient.Player.Number, RowIndex, *DecodeError);
			FilmedClient.GridTileErrors.Add({ FilmedClient.Player.Number, RowIndex, DecodeError });
			continue;
		}
		// The overview's downsampling: fitted to the tile height with the frame's own aspect.
		FPlayCheckGridTile& Tile = FilmedClient.GridTiles[RowIndex];
		Tile.Height = TileHeight;
		Tile.Width = FMath::Max(1, FMath::RoundToInt(FrameWidth * static_cast<double>(TileHeight) / FrameHeight));
		Tile.Pixels.SetNumUninitialized(Tile.Width * Tile.Height);
		const FImageView FrameView(FramePixels.GetData(), FrameWidth, FrameHeight, EGammaSpace::sRGB);
		const FImageView TileView(Tile.Pixels.GetData(), Tile.Width, Tile.Height, EGammaSpace::sRGB);
		FImageCore::ResizeImage(FrameView, TileView);
		++CutCount;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: cut %d of %d cross-client grid tiles for player %d at height %d",
		CutCount, FilmedClient.GridTileFilenames.Num(), FilmedClient.Player.Number, TileHeight);
}

void FPlayCheckBurstManager::LaunchCrossClientStage()
{
	check(IsInGameThread());
	check(FilmedClients.Num() > 1);
	check(!CrossClientStage.IsValid());

	FPlayCheckCrossClientInput Input;
	Input.GlyphAtlas = GetStampGlyphAtlas();
	Input.RunDirectory = ActiveOutputDirectory;
	Input.GridSkipReason = CrossClientGridSkipReason;
	Input.GridRowCount = ActiveOptions.bRealtime ? CrossClientGridMomentsWallClock.Num() : CrossClientGridEngineFrames.Num();
	// A recorder run's combined.mp4 is made from its clients' mp4s too; its grid stays on shared engine frames.
	Input.bRealtime = UsesRecorders();
	Input.TileHeight = FMath::Max(1, ActiveOptions.OverviewTileHeight);
	Input.Fps = ComputeRunPlaybackFps();
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		FPlayCheckCrossClientInputClient& InputClient = Input.Clients.AddDefaulted_GetRef();
		InputClient.Number = FilmedClient.Player.Number;
		InputClient.GridTiles = MoveTemp(FilmedClient.GridTiles);
		InputClient.GridTileLabels = FilmedClient.GridTileLabels;
		InputClient.GridTileErrors = FilmedClient.GridTileErrors;
		InputClient.FrameSize = FilmedClient.FrameSize;
		InputClient.Mp4Path = FilmedClient.RealtimeMp4Status == TEXT("ok") ? FilmedClient.RealtimeMp4Path : FString();
		InputClient.FirstFrameWallClock = FilmedClient.RealtimeFirstFrameWallClock;
		if (FilmedClient.bRecorderRows)
		{
			// Every client filmed frame n at one time on the run's clock, so each mp4 is placed by the time of its first
			// frame there and the same frame of every client lands in one frame of combined.mp4.
			InputClient.FirstFrameWallClock = FilmedClient.RecorderMp4TimeOriginHns < 0 ? -1.0 : static_cast<double>(FilmedClient.RecorderMp4TimeOriginHns) / 1.0e7;
		}
		for (const FString& Filename : FilmedClient.CapturedFrameFilenames)
		{
			const FPlayCheckFrameEngineClock* const EngineClock = FilmedClient.CapturedFrameEngineClockByFilename.Find(Filename);
			if (EngineClock != nullptr && EngineClock->EngineFrame >= 0)
			{
				InputClient.FramePathsByEngineFrame.Emplace(EngineClock->EngineFrame, FilmedClient.OutputDirectory / Filename);
			}
		}
		InputClient.FramePathsByEngineFrame.Sort([](const TPair<int64, FString>& Left, const TPair<int64, FString>& Right)
		{
			return Left.Key < Right.Key;
		});
	}

	IImageWrapperModule* const ImageWrapperModule = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	CrossClientStage = MakeUnique<FPlayCheckCrossClientInFlight>();
	CrossClientStage->StartSeconds = FPlatformTime::Seconds();
	const TSharedRef<std::atomic<bool>> bCancelRequested = CrossClientStage->bCancelRequested;
	const int32 ClientCount = Input.Clients.Num();
	const int32 RowCount = Input.GridRowCount;
	const int32 Fps = Input.Fps;
	CrossClientStage->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Input = MoveTemp(Input), ImageWrapperModule, bCancelRequested]()
		{
			return RunPlayCheckCrossClientStage(Input, *ImageWrapperModule, *bCancelRequested);
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	State = EPlayCheckBurstState::EncodingMp4;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager::LaunchCrossClientStage: composing the cross-client grid (%d rows, %d clients, alignment %ls) and combined.mp4 @ %d fps on a worker task (token %llu)",
		RowCount, ClientCount, *CrossClientGridAlignment, Fps, ActiveRunToken);
}

void FPlayCheckBurstManager::RestoreViewportSizes(const TCHAR* const Reason)
{
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.SizeOverride.IsValid())
		{
			FilmedClient.SizeOverride->Restore(Reason);
			FilmedClient.SizeOverride.Reset();
		}
	}
}

void FPlayCheckBurstManager::StopRealtimeRecorder(FPlayCheckFilmedClient& FilmedClient)
{
	check(FilmedClient.Recorder.IsValid());
	FPlayCheckRealtimeRecorder& Recorder = *FilmedClient.Recorder;
	Recorder.Stop();
	FilmedClient.CapturedFrameFilenames = Recorder.GetDeliveredFrameFilenames();
	FilmedClient.DeliveredFrameCount = FilmedClient.CapturedFrameFilenames.Num();
	// Each still's wall clock is its engine frame's on the run's schedule, so it is the still's own. Its other readings
	// are the ones taken on the game thread for the engine frame it shows: never readings taken when the name was
	// minted, which is an unbounded number of frames later. Its engine
	// frame is also kept on its own, whether or not readings were taken for it, to place shot ends.
	FilmedClient.CapturedFrameWallClockByFilename.Reset();
	FilmedClient.CapturedFrameTimingsByFilename.Reset();
	FilmedClient.CapturedFrameEngineClockByFilename.Reset();
	FilmedClient.CapturedFrameCameraByFilename.Reset();
	FilmedClient.RealtimeStillEngineFrameByFilename.Reset();
	int32 StillsWithoutReadings = 0;
	for (const FString& Filename : FilmedClient.CapturedFrameFilenames)
	{
		if (const double* const WallClock = Recorder.GetFrameWallClocks().Find(Filename))
		{
			FilmedClient.CapturedFrameWallClockByFilename.Add(Filename, *WallClock);
		}
		const uint64* const EngineFrame = Recorder.GetFrameEngineFrames().Find(Filename);
		if (EngineFrame != nullptr)
		{
			FilmedClient.RealtimeStillEngineFrameByFilename.Add(Filename, static_cast<int64>(*EngineFrame));
			// A recorder cannot be held for a settle, so it may have saved stills under one (capture_start running past
			// its first frame); said here, while the run still films, so the run's log tally has it.
			if (const FString* const UnsettledReason = !bLightingSettleWarned ? FindLightingUnsettledReason(static_cast<double>(*EngineFrame)) : nullptr)
			{
				bLightingSettleWarned = true;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: player %d's recording saved stills while lighting settled (%ls); frames rendered while it settles carry \"lighting_unsettled\" in manifest.json frame_timings[] -- judge lighting from the other frames",
					FilmedClient.Player.Number, **UnsettledReason);
			}
		}
		const FPlayCheckFrameReadings* const Readings = EngineFrame != nullptr
			? FilmedClient.RealtimeReadingsByEngineFrame.Find(static_cast<int64>(*EngineFrame))
			: nullptr;
		if (Readings == nullptr)
		{
			// Left without an entry, so its row keeps the sentinels rather than another frame's readings.
			++StillsWithoutReadings;
			continue;
		}
		FilmedClient.CapturedFrameTimingsByFilename.Add(Filename, TPair<double, int32>(Readings->WorldElapsedTime, Readings->WorldTickCounter));
		FilmedClient.CapturedFrameEngineClockByFilename.Add(Filename, Readings->EngineClock);
		if (Readings->Camera.IsSet())
		{
			FilmedClient.CapturedFrameCameraByFilename.Add(Filename, Readings->Camera.GetValue());
		}
	}
	if (StillsWithoutReadings > 0)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: %d of player %d's %d realtime stills show an engine frame no reading was taken for -- their clock and camera fields carry their sentinels (token %llu)",
			StillsWithoutReadings, FilmedClient.Player.Number, FilmedClient.CapturedFrameFilenames.Num(), ActiveRunToken);
	}
	TakeRecorderMp4(FilmedClient, Recorder);
	// Stills sampled while recording have the capture's size. With stills sheets or none, a frame of this run is a frame
	// of its mp4; stills auto that delivered no still has no frame size.
	FilmedClient.CaptureFrameSize = Recorder.GetFrameSize();
	FilmedClient.FrameSize = FilmedClient.CaptureFrameSize == FIntPoint::ZeroValue && ActiveOptions.Stills != EPlayCheckBurstStills::Auto
		? FilmedClient.Mp4Size : FilmedClient.CaptureFrameSize;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: realtime recorder for player %d stopped -- %d stills at %dx%d (%ls), mp4_status=%ls at %dx%d, mp4's first sample at %.6f, encoder %ls (token %llu)",
		FilmedClient.Player.Number, FilmedClient.DeliveredFrameCount, FilmedClient.FrameSize.X, FilmedClient.FrameSize.Y, *FilmedClient.FrameSource,
		*FilmedClient.RealtimeMp4Status, FilmedClient.Mp4Size.X, FilmedClient.Mp4Size.Y, FilmedClient.RealtimeFirstFrameWallClock,
		FilmedClient.bRealtimeEncoderFailedToOpen ? TEXT("refused to open") : TEXT("opened or never asked"), ActiveRunToken);
	FilmedClient.Recorder.Reset();
}

void FPlayCheckBurstManager::TakeRecorderMp4(FPlayCheckFilmedClient& FilmedClient, const FPlayCheckRealtimeRecorder& Recorder)
{
	// Each mp4 frame gets the readings of the engine frame it shows, as a still does, before they are dropped. An mp4 that
	// did not come out whole gets no index, as it places no shot end.
	FilmedClient.RealtimeMp4Frames.Reset();
	if (Recorder.GetMp4Status() == TEXT("ok"))
	{
		const TArray<FPlayCheckMuxedFrame>& MuxedFrames = Recorder.GetMuxedFrames();
		FilmedClient.RealtimeMp4Frames.Reserve(MuxedFrames.Num());
		int64 FirstMp4EngineFrame = -1;
		int64 LastMp4EngineFrame = -1;
		int32 Mp4FramesWithReadings = 0;
		for (const FPlayCheckMuxedFrame& MuxedFrame : MuxedFrames)
		{
			FPlayCheckMp4Frame& Mp4Frame = FilmedClient.RealtimeMp4Frames.AddDefaulted_GetRef();
			Mp4Frame.TimeHns = MuxedFrame.TimeHns;
			Mp4Frame.DurationHns = MuxedFrame.DurationHns;
			Mp4Frame.bKeyframe = MuxedFrame.bKeyframe;
			Mp4Frame.EngineFrame = MuxedFrame.EngineFrame;
			Mp4Frame.WallClockSeconds = MuxedFrame.PresentWallClockSeconds;
			if (MuxedFrame.EngineFrame < 0)
			{
				continue;
			}
			if (FirstMp4EngineFrame < 0)
			{
				FirstMp4EngineFrame = MuxedFrame.EngineFrame;
			}
			LastMp4EngineFrame = MuxedFrame.EngineFrame;
			if (const FPlayCheckFrameReadings* const Readings = FilmedClient.RealtimeReadingsByEngineFrame.Find(MuxedFrame.EngineFrame))
			{
				Mp4Frame.Readings = *Readings;
				++Mp4FramesWithReadings;
			}
		}
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: player %d's mp4 holds %d frame(s), engine frames %lld..%lld, %d with readings (token %llu)",
			FilmedClient.Player.Number, FilmedClient.RealtimeMp4Frames.Num(), FirstMp4EngineFrame, LastMp4EngineFrame, Mp4FramesWithReadings,
			ActiveRunToken);
		if (Mp4FramesWithReadings < FilmedClient.RealtimeMp4Frames.Num())
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: %d of player %d's %d mp4 frames show an engine frame no reading was taken for -- their lines in mp4_frames.jsonl carry the clock and camera sentinels (token %llu)",
				FilmedClient.RealtimeMp4Frames.Num() - Mp4FramesWithReadings, FilmedClient.Player.Number, FilmedClient.RealtimeMp4Frames.Num(),
				ActiveRunToken);
		}
		// Realtime films at whatever rate the editor renders, so a loaded GPU (several editors sharing it) leaves the clip far
		// sparser than record_fps, short events fall between its frames, and nothing in the footage says so.
		// Timed by the first and last frames whose present clock is known (-1 where the packet's frame was not found).
		const int32 FirstTimedIndex = FilmedClient.RealtimeMp4Frames.IndexOfByPredicate([](const FPlayCheckMp4Frame& Frame) { return Frame.WallClockSeconds >= 0.0; });
		const int32 LastTimedIndex = FilmedClient.RealtimeMp4Frames.FindLastByPredicate([](const FPlayCheckMp4Frame& Frame) { return Frame.WallClockSeconds >= 0.0; });
		const int32 Mp4FrameCount = LastTimedIndex - FirstTimedIndex + 1;
		const double Mp4WallSpan = FirstTimedIndex != INDEX_NONE && LastTimedIndex > FirstTimedIndex
			? FilmedClient.RealtimeMp4Frames[LastTimedIndex].WallClockSeconds - FilmedClient.RealtimeMp4Frames[FirstTimedIndex].WallClockSeconds : 0.0;
		if (ActiveOptions.bRealtime && Mp4WallSpan > 0.0)
		{
			FilmedClient.RealtimeDeliveredFps = static_cast<double>(Mp4FrameCount - 1) / Mp4WallSpan;
			const int32 RecordFps = FMath::Max(1, ActiveOptions.RecordFps);
			if (FilmedClient.RealtimeDeliveredFps < RealtimeDeliveredFpsWarnFraction * RecordFps)
			{
				// A frame-rate limit the console held caps the rate as surely as a shared GPU, so it is named first when there is one.
				const FString HeldLimits = FString::Join(FrameLimitsHeldByConsole, TEXT(", "));
				const FString LikelyCause = HeldLimits.IsEmpty()
					? FString(TEXT("typically because other editors or processes share the GPU"))
					: FString::Printf(TEXT("under %s held at console priority (frame_limits_held), or because other editors or processes share the GPU"), *HeldLimits);
				const TCHAR* const Remedy = HeldLimits.IsEmpty() ? TEXT("Close other editors") : TEXT("Set those limits back in the console, close other editors");
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckBurstManager: player %d's Realtime mp4 averaged %.1f fps against record_fps %d (%d frames over %.2f s) -- the editor rendered no faster, %ls; events shorter than %.0f ms can fall between frames. %ls, or film with Fixed or Dilation timing, whose frames do not depend on the frame rate (token %llu)",
					FilmedClient.Player.Number, FilmedClient.RealtimeDeliveredFps, RecordFps, Mp4FrameCount, Mp4WallSpan, *LikelyCause,
					1000.0 / FilmedClient.RealtimeDeliveredFps, Remedy, ActiveRunToken);
			}
		}
	}
	// No still was sampled: the rows are every SampleEveryEncodedFrames-th frame of the mp4, named as the recorder names
	// its stills, each with the readings of the frame it shows. Their PNGs are written from the mp4 before the sheets.
	if (ActiveOptions.bRealtime && bRealtimeStillsFromMp4 && !FilmedClient.RealtimeMp4Frames.IsEmpty())
	{
		ListRealtimeStillsFromMp4(FilmedClient, ActiveTag, ActiveRunTimestamp, ActiveOptions.SampleEveryEncodedFrames);
	}
	FilmedClient.RealtimeReadingsByEngineFrame.Empty();
	FilmedClient.RealtimeMp4Status = Recorder.GetMp4Status();
	// An mp4 that did not come out whole holds no footage to place a shot end on.
	FilmedClient.RealtimeLastMp4EngineFrame = FilmedClient.RealtimeMp4Status == TEXT("ok") ? Recorder.GetLastMp4EngineFrame() : -1;
	FilmedClient.RealtimeMp4Error = Recorder.GetMp4Error();
	FilmedClient.RealtimeMp4Note = Recorder.GetMp4Note();
	FilmedClient.RealtimeMp4Path = Recorder.GetMp4Path();
	FilmedClient.RealtimeFirstFrameWallClock = Recorder.GetFirstEncodedFrameWallClock();
	FilmedClient.bRealtimeEncoderFailedToOpen = Recorder.DidEncoderFailToOpen();
	FilmedClient.RealtimeNoFootageCause = Recorder.GetNoFootageCause();
	// The encode size is set only when the encoder opened.
	const bool bRealtimeEncoderOpened = Recorder.GetEncodeSize() != FIntPoint::ZeroValue;
	FilmedClient.RealtimeEncoderDroppedFrames = bRealtimeEncoderOpened ? Recorder.GetEncoderDroppedFrameCount() : -1;
	FilmedClient.RealtimeEncoderFenceTimeouts = bRealtimeEncoderOpened ? Recorder.GetEncoderFenceTimeoutCount() : -1;
	FilmedClient.bRealtimeSoftwareEncode = Recorder.IsSoftwareEncode();
	FilmedClient.RealtimeDroppedStills = Recorder.GetDroppedStillCount();
	FilmedClient.Mp4Size = FilmedClient.RealtimeMp4Status == TEXT("ok") ? Recorder.GetEncodeSize() : FIntPoint::ZeroValue;
}

FString FPlayCheckBurstManager::MakeMultiClientRunFailureReason() const
{
	TArray<FString> Reasons;
	if (!RealtimeEncoderFailedPlayers.IsEmpty())
	{
		Reasons.Add(FString::Printf(TEXT("realtime_encoder_failed: players %s"),
			*FString::JoinBy(RealtimeEncoderFailedPlayers, TEXT(", "), [](const int32 PlayerNumber) { return FString::FromInt(PlayerNumber); })));
	}
	if (!MultiClientFailureReason.IsEmpty())
	{
		Reasons.Add(MultiClientFailureReason);
	}
	return FString::Join(Reasons, TEXT("; "));
}

void FPlayCheckBurstManager::ChooseCrossClientGridMomentsWallClock()
{
	// Each client's stills by the wall clock they were presented at, over the span every client covered.
	TArray<TArray<TPair<double, int32>>> StillsByClient;
	double SpanStart = -MAX_dbl;
	double SpanEnd = MAX_dbl;
	TArray<TArray<FString>> SortedFilenamesByClient;
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		TArray<FString>& SortedFilenames = SortedFilenamesByClient.Add_GetRef(FilmedClient.CapturedFrameFilenames);
		SortCaptureFrameFilenames(SortedFilenames);
		TArray<TPair<double, int32>>& Stills = StillsByClient.AddDefaulted_GetRef();
		for (int32 StillIndex = 0; StillIndex < SortedFilenames.Num(); ++StillIndex)
		{
			if (const double* const WallClock = FilmedClient.CapturedFrameWallClockByFilename.Find(SortedFilenames[StillIndex]))
			{
				Stills.Emplace(*WallClock, StillIndex);
			}
		}
		if (Stills.IsEmpty())
		{
			CrossClientGridSkipReason = TEXT("no_still_from_every_client");
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckBurstManager: token=%llu composes no cross-client grid -- player %d delivered no realtime still", ActiveRunToken,
				FilmedClient.Player.Number);
			return;
		}
		Stills.Sort([](const TPair<double, int32>& Left, const TPair<double, int32>& Right) { return Left.Key < Right.Key; });
		SpanStart = FMath::Max(SpanStart, Stills[0].Key);
		SpanEnd = FMath::Min(SpanEnd, Stills.Last().Key);
	}
	if (SpanEnd < SpanStart)
	{
		CrossClientGridSkipReason = TEXT("no_time_span_every_client_covered");
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: token=%llu composes no cross-client grid -- the clients' stills share no time span (latest first %.3f, earliest last %.3f)",
			ActiveRunToken, SpanStart, SpanEnd);
		return;
	}

	// OverviewTiles moments evenly spaced over that span, and each client's still nearest each moment.
	const int32 MomentCount = SpanEnd > SpanStart ? ActiveOptions.OverviewTileCount : 1;
	for (int32 MomentIndex = 0; MomentIndex < MomentCount; ++MomentIndex)
	{
		CrossClientGridMomentsWallClock.Add(MomentCount > 1
			? SpanStart + (SpanEnd - SpanStart) * MomentIndex / (MomentCount - 1)
			: SpanStart);
	}
	for (int32 ClientIndex = 0; ClientIndex < FilmedClients.Num(); ++ClientIndex)
	{
		FPlayCheckFilmedClient& FilmedClient = FilmedClients[ClientIndex];
		const TArray<TPair<double, int32>>& Stills = StillsByClient[ClientIndex];
		for (const double Moment : CrossClientGridMomentsWallClock)
		{
			const TPair<double, int32>* NearestStill = &Stills[0];
			for (const TPair<double, int32>& Still : Stills)
			{
				if (FMath::Abs(Still.Key - Moment) < FMath::Abs(NearestStill->Key - Moment))
				{
					NearestStill = &Still;
				}
			}
			FilmedClient.GridTileFilenames.Add(SortedFilenamesByClient[ClientIndex][NearestStill->Value]);
			FilmedClient.GridTileLabels.Add(FString::Printf(TEXT("C%d S%04d"), FilmedClient.Player.Number, NearestStill->Value));
		}
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: token=%llu cross-client grid rows -- %d wall-clock moments over the %.3f s every client covered (%.6f..%.6f)",
		ActiveRunToken, CrossClientGridMomentsWallClock.Num(), SpanEnd - SpanStart, SpanStart, SpanEnd);
}

void FPlayCheckBurstManager::CollectCrossClientStage()
{
	check(IsInGameThread());
	check(CrossClientStage.IsValid() && CrossClientStage->Task.IsCompleted());
	CrossClientRecord = CrossClientStage->Task.GetResult();
	// Players are missing only from a combined.mp4 that was written.
	if (CrossClientRecord.CombinedMp4Status != TEXT("ok"))
	{
		CrossClientRecord.CombinedMissingPlayers.Reset();
	}
	bCrossClientStageRan = true;
	const double StageSeconds = FPlatformTime::Seconds() - CrossClientStage->StartSeconds;
	CrossClientStage.Reset();

	if (CrossClientRecord.GridStatus == TEXT("ok"))
	{
		const FString GridPath = ActiveOutputDirectory / CrossClientRecord.GridFilename;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: wrote %ls -- %dx%d, %d rows of %d clients aligned on %ls, %lld bytes, in %.2f s (token %llu)",
			*GridPath, CrossClientRecord.GridWidth, CrossClientRecord.GridHeight,
			CrossClientGridAlignment == TEXT("wall_clock") ? CrossClientGridMomentsWallClock.Num() : CrossClientGridEngineFrames.Num(), FilmedClients.Num(),
			*CrossClientGridAlignment, IFileManager::Get().FileSize(*GridPath), CrossClientRecord.GridSeconds, ActiveRunToken);
	}
	else
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: no cross-client grid for token=%llu -- %ls%ls%ls",
			ActiveRunToken, *CrossClientRecord.GridStatus, CrossClientRecord.GridError.IsEmpty() ? TEXT("") : TEXT(": "), *CrossClientRecord.GridError);
	}
	if (CrossClientRecord.CombinedMp4Status == TEXT("ok"))
	{
		const FString CombinedPath = ActiveOutputDirectory / CrossClientRecord.CombinedMp4Filename;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckBurstManager: wrote %ls -- %dx%d encoded, %d frames of a %dx%d client grid, %d held tiles, %lld bytes, in %.2f s (token %llu)",
			*CombinedPath, CrossClientRecord.CombinedWidth, CrossClientRecord.CombinedHeight, CrossClientRecord.CombinedFrameCount,
			CrossClientRecord.CombinedColumns, CrossClientRecord.CombinedRows, CrossClientRecord.CombinedHeldTiles,
			IFileManager::Get().FileSize(*CombinedPath), CrossClientRecord.CombinedSeconds, ActiveRunToken);
	}
	else
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckBurstManager: no combined.mp4 for token=%llu -- mp4_status=%ls%ls%ls",
			ActiveRunToken, *CrossClientRecord.CombinedMp4Status, CrossClientRecord.CombinedMp4Error.IsEmpty() ? TEXT("") : TEXT(": "),
			*CrossClientRecord.CombinedMp4Error);
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckBurstManager: token=%llu cross-client stage took %.2f s", ActiveRunToken, StageSeconds);
}

TSharedRef<FJsonObject> FPlayCheckBurstManager::MakeCrossClientGridJson() const
{
	const TSharedRef<FJsonObject> GridObj = MakeShared<FJsonObject>();
	GridObj->SetStringField(TEXT("status"), CrossClientRecord.GridStatus);
	if (CrossClientRecord.GridStatus == TEXT("ok"))
	{
		GridObj->SetStringField(TEXT("path"), CrossClientRecord.GridFilename);
	}
	else
	{
		GridObj->SetField(TEXT("path"), MakeShared<FJsonValueNull>());
	}
	if (CrossClientRecord.GridError.IsEmpty())
	{
		GridObj->SetField(TEXT("error"), MakeShared<FJsonValueNull>());
	}
	else
	{
		GridObj->SetStringField(TEXT("error"), CrossClientRecord.GridError);
	}
	TArray<TSharedPtr<FJsonValue>> PlayersArray;
	for (const int32 PlayerNumber : CollectFilmedPlayerNumbers())
	{
		PlayersArray.Add(MakeShared<FJsonValueNumber>(PlayerNumber));
	}
	GridObj->SetArrayField(TEXT("players"), PlayersArray);
	GridObj->SetStringField(TEXT("alignment"), CrossClientGridAlignment.IsEmpty() ? FString(TEXT("engine_frame")) : CrossClientGridAlignment);
	// The rows' moments in the alignment's own clock: engine_frame values, or wall-clock seconds for Realtime, whose
	// clients each sample their stills by their own count of frames, so their stills need not share an engine_frame.
	if (CrossClientGridAlignment == TEXT("wall_clock"))
	{
		TArray<TSharedPtr<FJsonValue>> MomentsArray;
		for (const double Moment : CrossClientGridMomentsWallClock)
		{
			MomentsArray.Add(MakeShared<FJsonValueNumber>(Moment));
		}
		GridObj->SetArrayField(TEXT("moments_wall_clock"), MomentsArray);
	}
	else
	{
		TArray<TSharedPtr<FJsonValue>> EngineFramesArray;
		for (const int64 EngineFrame : CrossClientGridEngineFrames)
		{
			EngineFramesArray.Add(MakeShared<FJsonValueNumber>(static_cast<double>(EngineFrame)));
		}
		GridObj->SetArrayField(TEXT("engine_frames"), EngineFramesArray);
	}
	// Every tile left black because its frame could not be decoded; empty when every tile was cut.
	TArray<TSharedPtr<FJsonValue>> TileErrorsArray;
	for (const FPlayCheckGridTileError& TileError : CrossClientRecord.GridTileErrors)
	{
		const TSharedRef<FJsonObject> TileErrorObj = MakeShared<FJsonObject>();
		TileErrorObj->SetNumberField(TEXT("player"), TileError.PlayerNumber);
		TileErrorObj->SetNumberField(TEXT("row"), TileError.Row);
		TileErrorObj->SetStringField(TEXT("error"), TileError.Error);
		TileErrorsArray.Add(MakeShared<FJsonValueObject>(TileErrorObj));
	}
	GridObj->SetArrayField(TEXT("tile_errors"), TileErrorsArray);
	GridObj->SetNumberField(TEXT("tile_height"), FMath::Max(1, ActiveOptions.OverviewTileHeight));
	GridObj->SetNumberField(TEXT("width"), CrossClientRecord.GridWidth);
	GridObj->SetNumberField(TEXT("height"), CrossClientRecord.GridHeight);
	return GridObj;
}

TSharedRef<FJsonObject> FPlayCheckBurstManager::MakeCombinedJson() const
{
	const TSharedRef<FJsonObject> CombinedObj = MakeShared<FJsonObject>();
	if (CrossClientRecord.CombinedMp4Status == TEXT("ok"))
	{
		CombinedObj->SetStringField(TEXT("mp4_path"), CrossClientRecord.CombinedMp4Filename);
	}
	else
	{
		CombinedObj->SetField(TEXT("mp4_path"), MakeShared<FJsonValueNull>());
	}
	// "partial" for a file written without some filmed player's footage; missing_players names them, and is empty otherwise.
	CombinedObj->SetStringField(TEXT("mp4_status"), GetCombinedMp4Status(CrossClientRecord));
	TArray<TSharedPtr<FJsonValue>> MissingPlayers;
	for (const int32 PlayerNumber : CrossClientRecord.CombinedMissingPlayers)
	{
		MissingPlayers.Add(MakeShared<FJsonValueNumber>(PlayerNumber));
	}
	CombinedObj->SetArrayField(TEXT("missing_players"), MissingPlayers);
	if (CrossClientRecord.CombinedMp4Error.IsEmpty())
	{
		CombinedObj->SetField(TEXT("mp4_error"), MakeShared<FJsonValueNull>());
	}
	else
	{
		CombinedObj->SetStringField(TEXT("mp4_error"), CrossClientRecord.CombinedMp4Error);
	}
	CombinedObj->SetStringField(TEXT("alignment"), ActiveOptions.bRealtime ? TEXT("wall_clock") : TEXT("engine_frame"));
	CombinedObj->SetNumberField(TEXT("columns"), CrossClientRecord.CombinedColumns);
	CombinedObj->SetNumberField(TEXT("rows"), CrossClientRecord.CombinedRows);
	CombinedObj->SetNumberField(TEXT("width"), CrossClientRecord.CombinedWidth);
	CombinedObj->SetNumberField(TEXT("height"), CrossClientRecord.CombinedHeight);
	CombinedObj->SetNumberField(TEXT("frame_count"), CrossClientRecord.CombinedFrameCount);
	CombinedObj->SetNumberField(TEXT("held_tiles"), CrossClientRecord.CombinedHeldTiles);
	CombinedObj->SetNumberField(TEXT("fps"), ComputeRunPlaybackFps());
	CombinedObj->SetNumberField(TEXT("keyframe_interval_frames"), PlayCheckMp4KeyframeIntervalFrames);
	return CombinedObj;
}

void FPlayCheckBurstManager::CompleteWithSuccess()
{
	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	// The editor throttle is process-global and nothing after this point needs a foreground-rate
	// editor. Released here rather than at collection, because a run started with no watcher (the Lua
	// mi.capture_start path, any C++ caller) may not be collected until some later capture begins.
	RestoreThrottleIfEngaged();
	FinishRunLog();
	// A run filming several players finishes one client here and moves on to the next.
	if (FilmedClients.Num() > 1)
	{
		FinishPipelineClient();
		return;
	}

	FPlayCheckBurstResult Result;
	Result.RunToken = ActiveRunToken;
	Result.LogErrorCount = RunLogErrorCount;
	Result.LogWarningCount = RunLogWarningCount;
	Result.LogScriptErrorCount = RunLogScriptErrorCount;
	Result.LogTopMessages = RunLogTopMessages;
	Result.Tag = ActiveTag;
	Result.RunTimestamp = ActiveRunTimestamp;
	Result.OutputDirectory = FilmedClient.OutputDirectory;
	Result.ManifestPath = FilmedClient.OutputDirectory / TEXT("manifest.json");

	Result.ContactSheetPaths.Reset();
	for (const FString& SheetFilename : ComposedSheetFilenames)
	{
		Result.ContactSheetPaths.Add(FilmedClient.OutputDirectory / SheetFilename);
	}
	Result.ContactSheetPath = (Result.ContactSheetPaths.Num() > 0) ? Result.ContactSheetPaths[0] : FString();
	Result.OverviewSheetPath = ComposedOverviewSheetFilename.IsEmpty()
		? FString()
		: FilmedClient.OutputDirectory / ComposedOverviewSheetFilename;

	Result.Mp4Status = Mp4StatusDuringRun;
	Result.Mp4Path = (Mp4StatusDuringRun == TEXT("ok"))
		? FilmedClient.OutputDirectory / FString::Printf(TEXT("%s.mp4"), *ActiveTag)
		: FString();
	Result.Mp4CodecUsed = ResolveMp4CodecLabel();
	Result.PlaybackFpsUsed = ResolvedPlaybackFpsUsed;
	Result.PlaybackFpsRequested = ResolvedPlaybackFpsRequested;

	Result.FrameCount = FilmedClient.DeliveredFrameCount;
	Result.MissingFrameCount = FilmedClient.MissingFrameFilenames.Num();
	Result.MissingFrameReasons = FilmedClient.LostFrameReasons;
	Result.Mp4Error = Mp4ErrorDuringRun;
	// A capture succeeds as long as PNGs + contact sheets landed, or a realtime run's mp4 did. Mp4 failure
	// is recorded in mp4_status; it does NOT mark bSuccess=false.
	Result.bSuccess = true;
	Result.bLightingRecipeSuppressed = bLightingRecipeSuppressedAtEnd;

	// Ordering rule: manifest MUST be written before PendingResult is populated, because
	// TryConsumeResult is what unblocks a waiting caller -- it must never observe a result
	// while the manifest file is still missing.
	const bool bManifestWritten = WriteManifestV2();
	// Known only once the manifest writer has decided whether to publish the index.
	Result.Mp4FramesPath = FilmedClient.Mp4FramesFilename.IsEmpty() ? FString() : FilmedClient.OutputDirectory / FilmedClient.Mp4FramesFilename;
	if (!bManifestWritten)
	{
		// The files a caller reads first are not there, so the run did not succeed. The new manifest
		// then lives only in the .tmp beside manifest.json -- which is absent, or a prior run's record
		// put back -- so the result names the .tmp.
		Result.bSuccess = false;
		Result.FailureReason = TEXT("manifest_write_failed");
		const FString TempManifestPath = Result.ManifestPath + TEXT(".tmp");
		if (FPaths::FileExists(TempManifestPath))
		{
			Result.ManifestPath = TempManifestPath;
		}
		Result.Clients.Add(MakePipelineClientResult());
		Result.Clients.Last().ManifestPath = Result.ManifestPath;
		Result.OtherPlayers = CollectOtherPlayerNumbers();
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager: failed token=%llu reason=%ls frames=%d",
			ActiveRunToken, *Result.FailureReason, FilmedClient.DeliveredFrameCount);
		// No manifest drops the frame PNGs, so they stay; those a backfill wrote back from the mp4 are in none, so they go.
		PipelineClient().bFramePngsDropped = false;
		PipelineClient().bMp4StillsUnlisted = bBackfillRun && FilmedClient.bMp4StillsWritten;
		PublishResult(MoveTemp(Result), EPlayCheckBurstState::Failed);
		return;
	}
	// The run's one filmed player's share, the same files as above.
	Result.Clients.Add(MakePipelineClientResult());
	Result.Clients.Last().ManifestPath = Result.ManifestPath;
	Result.OtherPlayers = CollectOtherPlayerNumbers();

	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckBurstManager: completed token=%llu success=%d mp4_status=%ls sheets=%d frames=%d",
		ActiveRunToken, Result.bSuccess ? 1 : 0, *Result.Mp4Status,
		Result.ContactSheetPaths.Num(), FilmedClient.DeliveredFrameCount);
	PublishResult(MoveTemp(Result), EPlayCheckBurstState::Completed);
}

void FPlayCheckBurstManager::CompleteWithFailure(const FString& Reason, const bool bWriteManifest)
{
	const FPlayCheckFilmedClient& FilmedClient = PipelineClient();
	// A failure can fire from ComposingSheets before the finalize-path restore runs (e.g. sheet
	// composition failed). Restore fixed timestep here so a failed capture never leaves PIE stuck, and
	// the editor throttle for the same reason as on the success path.
	RestoreFixedTimestepIfEngaged();
	RestoreTimeDilationIfEngaged();
	RestoreThrottleIfEngaged();
	// Before any manifest is written, a multi-client one included, so log_summary is filled.
	FinishRunLog();

	// Sheet composition failed before the mp4 stage was ever reached, so Mp4StatusDuringRun
	// is still empty. Stamp a documented sentinel so the manifest never serializes an empty
	// mp4_status (consumers only handle the documented value set).
	if (Mp4StatusDuringRun.IsEmpty())
	{
		Mp4StatusDuringRun = TEXT("skipped:sheet_failed");
	}

	// A run filming several players lands this client's manifest and goes on to the next client's passes, so
	// every client after a failing one still gets its sheets, its stamp and its mp4; once the last is done the
	// run fails as one, naming the first client that failed. An abort ends every client at once instead
	// (AbortMultiClientRun).
	if (FilmedClients.Num() > 1)
	{
		// The rate its frames play at, as every other client's manifest records it, even when this client failed
		// before the step that resolves it.
		if (ResolvedPlaybackFpsUsed <= 0)
		{
			ResolvedPlaybackFpsRequested = ActiveOptions.PlaybackFpsRequested;
			ResolvedPlaybackFpsUsed = ComputeRunPlaybackFps();
		}
		const bool bManifestWritten = bWriteManifest && WritePipelineClientManifestAndShare();
		if (!bWriteManifest)
		{
			CompletedClientResults.Add(MakePipelineClientResult());
		}
		if (MultiClientFailureReason.IsEmpty())
		{
			MultiClientFailureReason = FString::Printf(TEXT("%s: player %d"), *Reason, FilmedClient.Player.Number);
		}
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: token=%llu player %d failed (%ls) -- its manifest %ls, and the run goes on with the clients after it and fails once they are done",
			ActiveRunToken, FilmedClient.Player.Number, *Reason, bManifestWritten ? TEXT("is written") : TEXT("was NOT written"));
		AdvanceMultiClientPipeline();
		return;
	}

	FPlayCheckBurstResult Result;
	Result.RunToken = ActiveRunToken;
	Result.LogErrorCount = RunLogErrorCount;
	Result.LogWarningCount = RunLogWarningCount;
	Result.LogScriptErrorCount = RunLogScriptErrorCount;
	Result.LogTopMessages = RunLogTopMessages;
	Result.FailureReason = Reason;
	Result.Tag = ActiveTag;
	Result.RunTimestamp = ActiveRunTimestamp;
	Result.OutputDirectory = FilmedClient.OutputDirectory;
	Result.ManifestPath = FilmedClient.OutputDirectory / TEXT("manifest.json");

	Result.ContactSheetPaths.Reset();
	for (const FString& SheetFilename : ComposedSheetFilenames)
	{
		Result.ContactSheetPaths.Add(FilmedClient.OutputDirectory / SheetFilename);
	}
	Result.ContactSheetPath = (Result.ContactSheetPaths.Num() > 0) ? Result.ContactSheetPaths[0] : FString();
	Result.OverviewSheetPath = ComposedOverviewSheetFilename.IsEmpty()
		? FString()
		: FilmedClient.OutputDirectory / ComposedOverviewSheetFilename;

	Result.Mp4Status = Mp4StatusDuringRun;  // possibly empty
	// A failure after the mp4 was written (a manifest that could not be moved into place) still
	// publishes that mp4.
	Result.Mp4Path = (Mp4StatusDuringRun == TEXT("ok"))
		? FilmedClient.OutputDirectory / FString::Printf(TEXT("%s.mp4"), *ActiveTag)
		: FString();
	Result.Mp4CodecUsed = ResolveMp4CodecLabel();
	Result.PlaybackFpsUsed = ResolvedPlaybackFpsUsed;
	Result.PlaybackFpsRequested = ResolvedPlaybackFpsRequested;

	Result.FrameCount = FilmedClient.DeliveredFrameCount;
	Result.MissingFrameCount = FilmedClient.MissingFrameFilenames.Num();
	Result.MissingFrameReasons = FilmedClient.LostFrameReasons;
	Result.Mp4Error = Mp4ErrorDuringRun;
	Result.bSuccess = false;
	Result.FailureCause = MakePlayerFailureCause(FilmedClient.Player.Number, FilmedClient.FailureCause);
	Result.bLightingRecipeSuppressed = bLightingRecipeSuppressedAtEnd;

	const bool bManifestInPlace = bWriteManifest && WriteManifestV2();
	if (bWriteManifest && !bManifestInPlace)
	{
		// As on the success path: the manifest this failure did write lives only in the .tmp beside
		// manifest.json, so the result names that and not a file that is absent or a prior run's.
		const FString TempManifestPath = Result.ManifestPath + TEXT(".tmp");
		if (FPaths::FileExists(TempManifestPath))
		{
			Result.ManifestPath = TempManifestPath;
		}
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckBurstManager: token=%llu failed (%ls) and its manifest could not be moved into place either -- the result names %ls",
			ActiveRunToken, *Reason, *Result.ManifestPath);
		// No manifest in place drops the frame PNGs, so they stay.
		PipelineClient().bFramePngsDropped = false;
	}
	// Empty when no manifest was written: only the manifest writer names the client's index.
	Result.Mp4FramesPath = FilmedClient.Mp4FramesFilename.IsEmpty() ? FString() : FilmedClient.OutputDirectory / FilmedClient.Mp4FramesFilename;
	// The run's one filmed player's share, the same files as above.
	Result.Clients.Add(MakePipelineClientResult());
	Result.Clients.Last().ManifestPath = Result.ManifestPath;
	Result.OtherPlayers = CollectOtherPlayerNumbers();

	UE_LOGF(LogPlayCheck, Error,
		"FPlayCheckBurstManager: failed token=%llu reason=%ls frames=%d",
		ActiveRunToken, *Reason, FilmedClient.DeliveredFrameCount);
	// A backfill that ends with its manifest as filmed leaves the folder as it found it: the frames it wrote back from
	// the mp4 are in no manifest.
	PipelineClient().bMp4StillsUnlisted = bBackfillRun && !bManifestInPlace && FilmedClient.bMp4StillsWritten;
	PublishResult(MoveTemp(Result), EPlayCheckBurstState::Failed);
}

void FPlayCheckBurstManager::FinishRunLog()
{
	if (!RunLog.IsValid())
	{
		return;
	}
	RunLog->Summarize(RunLogErrorCount, RunLogWarningCount, RunLogScriptErrorCount, RunLogTopMessages);
	RunLog.Reset();
	if (RunLogErrorCount > 0)
	{
		// Errors rank first, so the first top message is an error unless the 1000 distinct-line cap
		// filled with warnings before the first error.
		const UE::PlayCheckScene::FLogMessageCount* const TopError = RunLogTopMessages.FindByPredicate(
			[](const UE::PlayCheckScene::FLogMessageCount& Message) { return Message.Verbosity != TEXT("Warning"); });
		const FString TopErrorText = TopError
			? FString::Printf(TEXT("%dx %s: %s"), TopError->Count, *TopError->Category, *TopError->Message)
			: FString(TEXT("not tracked"));
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckBurstManager: token=%llu logged %d error(s) (%d of them Blueprint script exceptions) and %d warning(s) while filming. Most frequent: %ls (manifest.json log_summary lists the rest)",
			ActiveRunToken, RunLogErrorCount, RunLogScriptErrorCount, RunLogWarningCount, *TopErrorText);
	}
}

TSharedRef<FJsonObject> FPlayCheckBurstManager::MakeLogSummaryJson() const
{
	const TSharedRef<FJsonObject> LogSummaryObj = MakeShared<FJsonObject>();
	LogSummaryObj->SetNumberField(TEXT("error_count"), RunLogErrorCount);
	LogSummaryObj->SetNumberField(TEXT("warning_count"), RunLogWarningCount);
	LogSummaryObj->SetNumberField(TEXT("script_error_count"), RunLogScriptErrorCount);
	TArray<TSharedPtr<FJsonValue>> TopMessagesArray;
	for (const UE::PlayCheckScene::FLogMessageCount& Message : RunLogTopMessages)
	{
		const TSharedRef<FJsonObject> MessageObj = MakeShared<FJsonObject>();
		MessageObj->SetStringField(TEXT("category"), Message.Category);
		MessageObj->SetStringField(TEXT("verbosity"), Message.Verbosity);
		MessageObj->SetStringField(TEXT("message"), Message.Message);
		if (!Message.CallStack.IsEmpty())
		{
			MessageObj->SetStringField(TEXT("call_stack"), Message.CallStack);
		}
		MessageObj->SetNumberField(TEXT("count"), Message.Count);
		TopMessagesArray.Add(MakeShared<FJsonValueObject>(MessageObj));
	}
	LogSummaryObj->SetArrayField(TEXT("top_messages"), TopMessagesArray);
	return LogSummaryObj;
}

void FPlayCheckBurstManager::ResetActiveRunState()
{
	// Every exit from EncodingMp4 collects or cancels the encode first, and every exit from
	// ComposingSheets collects the compose and the stamp pass; a reset over a live one would leave a
	// worker writing into a run directory nothing owns any more.
	check(!Mp4Encode.IsValid());
	check(!StampPass.IsValid());
	check(!SheetCompose.IsValid());
	check(!Mp4StillsWrite.IsValid());
	check(!CrossClientStage.IsValid());
	check(!FrameDelete.IsValid());
	// The flush and every abort harvest the PNG writes first, for the same reason.
	for (const FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		check(FilmedClient.PendingPngWrites.IsEmpty());
	}
	RunLog.Reset();
	RunLogErrorCount = 0;
	RunLogWarningCount = 0;
	RunLogScriptErrorCount = 0;
	RunLogTopMessages.Reset();

	// Final safety net: if a run is torn down mid-capture (OnWorldTeardown) the finalize/failure
	// restores never ran. Restore here before clearing state. Idempotent via the engaged flags.
	RestoreFixedTimestepIfEngaged();
	RestoreTimeDilationIfEngaged();
	RestoreThrottleIfEngaged();
	RestoreScreenMessagesIfSuppressed();
	bTimeDilationSetByCapture = false;
	AppliedTimeDilation = 1.0f;
	bTimeDilationObserved = false;
	TimeDilationRestoreOutcome.Reset();
	TimeDilationWorldSettings.Reset();
	AdditionalSlowedWorlds.Reset();
	ReloadedTimeDilationRecord.Reset();
	ReloadedFilmedMp4 = FFilmedMp4Record();
	ReloadedManifestRoot.Reset();
	TimeDilationWorldAtBegin.Reset();
	bRunWorldsRecorded = false;
	SlowedWorldName.Reset();
	FilmingTicksOffExpectedTimeDilation = 0;

	// An undrained result belongs to the run being torn down, and once ActiveRunToken is cleared no
	// caller can ever reach it again (HasResult/TryConsumeResult both match on the active token).
	// Clearing it keeps a dead payload from outliving its run.
	PendingResult.Reset();

	State = EPlayCheckBurstState::Idle;
	ActiveRunToken = 0;
	ActiveTag.Reset();
	ActiveRunTimestamp.Reset();
	ActiveOutputDirectory.Reset();
	ActiveOptions = FPlayCheckBurstOptions();
	ActiveTimingModeName.Reset();
	ActiveManifestVersion = CurrentManifestVersion;
	RequestedFrameCount = 0;
	FramesUntilNextRequest = 0;
	WarmupFramesRemaining = 0;
	bEndRequested = false;
	bBackfillRun = false;
	bGpuRecorderRun = false;
	RecorderFps = 30;
	PendingFrameNumber = 0;
	PendingFrameTimeHns = 0;
	RecorderFirstDueSeconds = -1.0;
	bLightingRecipeSuppressedAtEnd = false;
	// A realtime recorder still running (a world teardown mid-capture) detaches its present hook and finalizes
	// before its client record, which owns it, goes.
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.Recorder.IsValid())
		{
			FilmedClient.Recorder->Stop();
			FilmedClient.Recorder.Reset();
		}
	}
	// The flush and every abort stop the frame reader and the rings; this is the safety net, and nothing they still held is
	// written.
	if (FrameReader.IsValid())
	{
		TArray<FPlayCheckWindowFrame> Discarded;
		FrameReader->Stop(Discarded);
		FrameReader.Reset();
	}
	for (FPlayCheckFilmedClient& FilmedClient : FilmedClients)
	{
		if (FilmedClient.FrameRing.IsValid())
		{
			FilmedClient.FrameRing->Stop(FPlayCheckReadbackRing::EStopMode::FailInFlight);
			FilmedClient.FrameRing.Reset();
		}
	}
	RestoreHiddenOverlays();
	RestoreViewportSizes(TEXT("run state reset"));
	FilmedClients.Reset();
	PipelineClientIndex = 0;
	CompletedClientResults.Reset();
	MultiClientFailureReason.Reset();
	CrossClientGridAlignment.Reset();
	CrossClientGridEngineFrames.Reset();
	CrossClientGridMomentsWallClock.Reset();
	CrossClientGridSkipReason.Reset();
	RealtimeEncoderFailedPlayers.Reset();
	CrossClientRecord = FPlayCheckCrossClientRecord();
	bCrossClientStageRan = false;
	PlayersAtBegin.Reset();
	bStampPassDone = false;
	StampedCount = 0;
	StampWaitTickCount = 0;
	bSheetsComposed = false;
	InputBurnIn.Reset();
	bInputBurnInDecided = false;
	bInputBurnInNoRendererLogged = false;

	ResetComposedSheets();
	Mp4StatusDuringRun.Reset();
	bMp4EncodeAttempted = false;
	Mp4ErrorDuringRun.Reset();
	Mp4NoteDuringRun.Reset();
	ResolvedPlaybackFpsRequested = 0;
	ResolvedPlaybackFpsUsed = 0;

	Mp4CodecLabelOverride.Reset();
}
