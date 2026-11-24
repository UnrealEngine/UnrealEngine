// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckStills.h"
#include "PlayCheckFrameSource.h"
#include "PlayCheckGlyphAtlas.h"
#include "PlayCheckModule.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace PlayCheckStillsPrivate
{
	const TCHAR* const ShuttingDownError = TEXT("PlayCheck is shutting down");
	const TCHAR* const StillsFolderName = TEXT("stills");
	const TCHAR* const IndexFilename = TEXT("index.json");
	// The box each frame of a sheet is fitted into, keeping its shape.
	constexpr int32 SheetTileWidth = 480;
	constexpr int32 SheetTileHeight = 270;

	// Full frames held by PNG writes still compressing: one for each worker likely to be free, within 256 MB of pixels.
	// Compressing a frame takes several times as long as decoding one, so fewer would leave the decoder waiting.
	int32 GetMaxPngWritesInFlight(const FIntPoint FrameSize)
	{
		constexpr int64 MaxPixelsInFlight = 64ll * 1024 * 1024;
		const int64 FramesInMemory = MaxPixelsInFlight / FMath::Max<int64>(1, static_cast<int64>(FrameSize.X) * FrameSize.Y);
		return static_cast<int32>(FMath::Clamp<int64>(FMath::Min<int64>(FPlatformMisc::NumberOfWorkerThreadsToSpawn() - 2, FramesInMemory), 1, 12));
	}

	bool IsUsableSeconds(const double Seconds)
	{
		return FMath::IsFinite(Seconds) && Seconds >= 0.0;
	}

	// The first and last frame of [FromSeconds, ToSeconds] in Source. A range reaching past the recording's end stops at
	// its last frame; one starting past it holds nothing.
	bool ResolveRange(const IPlayCheckFrameSource& Source, const TOptional<double>& FromSeconds, const TOptional<double>& ToSeconds,
		int32& OutFirst, int32& OutLast, FString& OutError)
	{
		const TArray<FPlayCheckSourceFrame>& Frames = Source.GetFrames();
		check(!Frames.IsEmpty());
		const double EndSeconds = Frames.Last().TimeSeconds + Frames.Last().DurationSeconds;
		OutFirst = 0;
		OutLast = Frames.Num() - 1;
		if (FromSeconds.IsSet() && FromSeconds.GetValue() > Frames[0].TimeSeconds)
		{
			OutFirst = Source.FindFrameAt(FromSeconds.GetValue());
			if (OutFirst == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("the range starts at %g s, past the recording's %d frames, which end at %.3f s"),
					FromSeconds.GetValue(), Frames.Num(), EndSeconds);
				return false;
			}
		}
		if (ToSeconds.IsSet() && ToSeconds.GetValue() < EndSeconds)
		{
			OutLast = Source.FindFrameAt(ToSeconds.GetValue());
		}
		if (OutLast == INDEX_NONE || OutLast < OutFirst)
		{
			OutError = FString::Printf(TEXT("the range %g..%g s holds no frame of the recording, whose %d frames run from %.3f to %.3f s"),
				FromSeconds.Get(0.0), ToSeconds.Get(EndSeconds), Frames.Num(), Frames[0].TimeSeconds, EndSeconds);
			return false;
		}
		return true;
	}

	// A run's own mp4 is named for the run; any other mp4 for itself, so two recordings in one folder never share a name.
	FString MakeFilePrefix(const FPlayCheckStillsSource& Source)
	{
		return !Source.bNoManifest && !Source.Tag.IsEmpty() && !Source.RunTimestamp.IsEmpty()
			? FString::Printf(TEXT("%s_%s"), *Source.Tag, *Source.RunTimestamp)
			: FPaths::GetBaseFilename(Source.Mp4Path);
	}

	FString MakeIndexFilename(const FPlayCheckStillsSource& Source)
	{
		return Source.bNoManifest ? FString::Printf(TEXT("%s_%s"), *FPaths::GetBaseFilename(Source.Mp4Path), IndexFilename) : FString(IndexFilename);
	}

	FPlayCheckStillsSource MakeSource(const FPlayCheckRecording& Recording, const IPlayCheckFrameSource& Frames, const FString& Note)
	{
		FPlayCheckStillsSource Source;
		Source.Mp4Path = Recording.Mp4Path;
		Source.Directory = Recording.Directory;
		Source.Tag = Recording.Tag;
		Source.RunTimestamp = Recording.RunTimestamp;
		Source.TimingMode = Recording.TimingMode;
		Source.Player = Recording.Player;
		Source.Mp4FrameCount = Frames.GetFrames().Num();
		Source.Mp4DurationSeconds = Frames.GetFrames().Last().TimeSeconds + Frames.GetFrames().Last().DurationSeconds;
		Source.FrameSize = Frames.GetFrameSize();
		Source.PixelFormat = Frames.GetPixelFormatName();
		Source.RowSource = Recording.RowSource;
		Source.bNoManifest = Recording.bNoManifest;
		Source.Note = Note;
		return Source;
	}

	// Directory is the recording's folder, where a frame its run saved would be.
	FPlayCheckStill MakeStill(const FPlayCheckSourceFrame& Frame, const FString& Directory)
	{
		FPlayCheckStill Still;
		Still.Mp4Frame = Frame.Index;
		Still.Mp4TimeSeconds = Frame.TimeSeconds;
		if (Frame.Row.IsValid())
		{
			const FJsonObject& Row = *Frame.Row;
			Row.TryGetNumberField(TEXT("engine_frame"), Still.EngineFrame);
			Row.TryGetNumberField(TEXT("wall_clock_time"), Still.WallClockSeconds);
			Row.TryGetNumberField(TEXT("world_elapsed_time"), Still.WorldElapsedTime);
			Row.TryGetNumberField(TEXT("world_tick_counter"), Still.WorldTickCounter);
			Row.TryGetNumberField(TEXT("world_time_seconds"), Still.WorldTimeSeconds);
			// A frame_timings[] row names its frame as "file", an mp4_frames.jsonl line as "still"; either may be null, and
			// a run that kept no frame PNG still names them.
			if (!Row.TryGetStringField(TEXT("file"), Still.RunFrameFile))
			{
				Row.TryGetStringField(TEXT("still"), Still.RunFrameFile);
			}
			if (!IsPlayCheckRunFileName(Still.RunFrameFile) || !IFileManager::Get().FileExists(*(Directory / Still.RunFrameFile)))
			{
				Still.RunFrameFile.Reset();
			}
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Still.RowJson);
			FJsonSerializer::Serialize(Frame.Row.ToSharedRef(), Writer);
		}
		return Still;
	}

	bool WritePng(IImageWrapperModule& ImageWrapperModule, const FString& Path, const TArray<FColor>& Pixels, const FIntPoint Size)
	{
		const TSharedPtr<IImageWrapper> Writer = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		check(Writer.IsValid());
		if (!Writer->SetRaw(Pixels.GetData(), static_cast<int64>(Pixels.Num()) * sizeof(FColor), Size.X, Size.Y, ERGBFormat::BGRA, 8))
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckStills: could not encode %ls as a PNG", *Path);
			return false;
		}
		if (!FFileHelper::SaveArrayToFile(Writer->GetCompressed(/*Quality=*/0), *Path))
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckStills: could not write %ls", *Path);
			return false;
		}
		return true;
	}

	// PNGs compressing on worker tasks while the caller decodes the next frame, a bounded number at once.
	class FPngWrites
	{
	public:
		explicit FPngWrites(IImageWrapperModule& InImageWrapperModule)
			: ImageWrapperModule(InImageWrapperModule)
		{
		}

		void Queue(const FString& Path, TArray<FColor>&& Pixels, const FIntPoint Size)
		{
			const int32 MaxInFlight = GetMaxPngWritesInFlight(Size);
			while (InFlight.Num() >= MaxInFlight)
			{
				CollectOldest();
			}
			FWrite& Write = InFlight.AddDefaulted_GetRef();
			Write.Path = Path;
			Write.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
				[Module = &ImageWrapperModule, Path, Pixels = MoveTemp(Pixels), Size]()
				{
					return WritePng(*Module, Path, Pixels, Size);
				},
				UE::Tasks::ETaskPriority::BackgroundNormal);
		}

		// Waits for every write; the paths that could not be written.
		TArray<FString> Finish()
		{
			while (!InFlight.IsEmpty())
			{
				CollectOldest();
			}
			return MoveTemp(FailedPaths);
		}

		// Seconds the caller has spent waiting for a write to finish.
		double GetWaitSeconds() const { return WaitSeconds; }

	private:
		struct FWrite
		{
			FString Path;
			UE::Tasks::TTask<bool> Task;
		};

		void CollectOldest()
		{
			const double StartSeconds = FPlatformTime::Seconds();
			if (!InFlight[0].Task.GetResult())
			{
				FailedPaths.Add(InFlight[0].Path);
			}
			WaitSeconds += FPlatformTime::Seconds() - StartSeconds;
			InFlight.RemoveAt(0);
		}

		IImageWrapperModule& ImageWrapperModule;
		TArray<FWrite> InFlight;
		TArray<FString> FailedPaths;
		double WaitSeconds = 0.0;
	};

	TArray<TSharedPtr<FJsonValue>> MakeSizeValues(const FIntPoint Size)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		Values.Add(MakeShared<FJsonValueNumber>(Size.X));
		Values.Add(MakeShared<FJsonValueNumber>(Size.Y));
		return Values;
	}

	TSharedRef<FJsonObject> MakeFrameEntry(const FPlayCheckSourceFrame& Frame)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetNumberField(TEXT("mp4_frame"), Frame.Index);
		Entry->SetNumberField(TEXT("mp4_time_seconds"), Frame.TimeSeconds);
		Entry->SetNumberField(TEXT("mp4_duration_seconds"), Frame.DurationSeconds);
		if (Frame.Row.IsValid())
		{
			Entry->SetObjectField(TEXT("row"), Frame.Row);
		}
		else
		{
			Entry->SetField(TEXT("row"), MakeShared<FJsonValueNull>());
		}
		return Entry;
	}

	void SetStringOrNull(FJsonObject& Object, const TCHAR* const Field, const FString& Value)
	{
		if (Value.IsEmpty())
		{
			Object.SetField(Field, MakeShared<FJsonValueNull>());
		}
		else
		{
			Object.SetStringField(Field, Value);
		}
	}

	// Replaces the recording's index with what one call wrote.
	bool WriteIndex(const FString& IndexPath, const FPlayCheckStillsSource& Source, const TArray<TSharedPtr<FJsonValue>>& Stills,
		const TArray<TSharedPtr<FJsonValue>>& Sheets, FString& OutError)
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		// Beside the stills folder.
		Root->SetStringField(TEXT("mp4"), FPaths::GetCleanFilename(Source.Mp4Path));
		SetStringOrNull(*Root, TEXT("tag"), Source.Tag);
		SetStringOrNull(*Root, TEXT("run_timestamp"), Source.RunTimestamp);
		SetStringOrNull(*Root, TEXT("timing_mode"), Source.TimingMode);
		if (Source.Player != INDEX_NONE)
		{
			Root->SetNumberField(TEXT("player"), Source.Player);
		}
		else
		{
			Root->SetField(TEXT("player"), MakeShared<FJsonValueNull>());
		}
		Root->SetNumberField(TEXT("mp4_frame_count"), Source.Mp4FrameCount);
		Root->SetNumberField(TEXT("mp4_duration_seconds"), Source.Mp4DurationSeconds);
		Root->SetArrayField(TEXT("frame_size"), MakeSizeValues(Source.FrameSize));
		// Decoded from a lossy encode: close to the filmed frames, not equal to them.
		Root->SetStringField(TEXT("pixel_format"), Source.PixelFormat);
		SetStringOrNull(*Root, TEXT("row_source"), Source.RowSource);
		Root->SetBoolField(TEXT("no_manifest"), Source.bNoManifest);
		SetStringOrNull(*Root, TEXT("note"), Source.Note);
		Root->SetArrayField(TEXT("stills"), Stills);
		Root->SetArrayField(TEXT("contact_sheets"), Sheets);

		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Root, Writer);
		// A reader never sees half an index.
		const FString TempPath = IndexPath + TEXT(".tmp");
		if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			|| !IFileManager::Get().Move(*IndexPath, *TempPath, /*Replace=*/true))
		{
			OutError = FString::Printf(TEXT("could not write %s"), *IndexPath);
			return false;
		}
		return true;
	}

	bool IsCancelled(const std::atomic<bool>* const bCancelRequested)
	{
		return bCancelRequested != nullptr && bCancelRequested->load(std::memory_order_relaxed);
	}

	// Opens the recording a request names. False with OutError; OutSource says what was read once the mp4 is open.
	bool OpenRecording(const FString& Run, const int32 Player, TUniquePtr<IPlayCheckFrameSource>& OutFrames, FPlayCheckStillsSource& OutSource,
		FString& OutError)
	{
		FPlayCheckRecording Recording;
		if (!ReadPlayCheckRecording(Run, Player, Recording, OutError))
		{
			return false;
		}
		FString Note;
		OutFrames = OpenPlayCheckFrameSource(Recording, Note, OutError);
		if (!OutFrames.IsValid())
		{
			return false;
		}
		OutSource = MakeSource(Recording, *OutFrames, Note);
		return true;
	}
}

void WritePlayCheckFramePngs(IPlayCheckFrameSource& Source, const TConstArrayView<int32> Frames, const TConstArrayView<FString> Paths,
	IImageWrapperModule& ImageWrapperModule, const std::atomic<bool>* const bCancel, FPlayCheckFramePngsOutcome& Out)
{
	using namespace PlayCheckStillsPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckStills_WriteFramePngs);
	check(Frames.Num() == Paths.Num());
	Out = FPlayCheckFramePngsOutcome();
	FPngWrites Writes(ImageWrapperModule);
	TMap<FString, int32> PlaceByPath;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		if (IsCancelled(bCancel))
		{
			Out.bCancelled = true;
			Out.FirstNotReached = Index;
			break;
		}
		TArray<FColor> Pixels;
		FString Error;
		const double StartSeconds = FPlatformTime::Seconds();
		const bool bDecoded = Source.ReadFrame(Frames[Index], Pixels, Error);
		Out.DecodeSeconds += FPlatformTime::Seconds() - StartSeconds;
		if (!bDecoded)
		{
			if (Out.NotDecoded.IsEmpty())
			{
				Out.DecodeError = MoveTemp(Error);
			}
			Out.NotDecoded.Add(Index);
			continue;
		}
		PlaceByPath.Add(Paths[Index], Index);
		Writes.Queue(Paths[Index], MoveTemp(Pixels), Source.GetFrameSize());
	}
	for (const FString& FailedPath : Writes.Finish())
	{
		if (Out.NotWritten.IsEmpty())
		{
			Out.WriteError = FString::Printf(TEXT("could not write %s"), *FailedPath);
		}
		Out.NotWritten.Add(PlaceByPath.FindChecked(FailedPath));
	}
	Out.NotWritten.Sort();
	Out.WriteWaitSeconds = Writes.GetWaitSeconds();
}

FPlayCheckMp4StillsOutcome WritePlayCheckMp4Stills(const FString& Mp4Path, const TConstArrayView<int32> Frames, const TConstArrayView<FString> Paths,
	const FIntPoint PictureSize, IImageWrapperModule& ImageWrapperModule, const std::atomic<bool>& bCancel)
{
	FPlayCheckMp4StillsOutcome Outcome;
	const double StartSeconds = FPlatformTime::Seconds();
	// Before the mp4 is opened: a cancelled task may be running on a thread Media Foundation must not decode on.
	if (bCancel.load(std::memory_order_relaxed))
	{
		Outcome.Pngs.bCancelled = true;
		Outcome.Pngs.FirstNotReached = 0;
		return Outcome;
	}
	FString JoinNote;
	const TUniquePtr<IPlayCheckFrameSource> Source = OpenPlayCheckMp4FrameSource(Mp4Path, TArray<TSharedPtr<FJsonObject>>(), PictureSize, JoinNote,
		Outcome.OpenError);
	if (Source.IsValid())
	{
		WritePlayCheckFramePngs(*Source, Frames, Paths, ImageWrapperModule, &bCancel, Outcome.Pngs);
		Outcome.FrameSize = Source->GetFrameSize();
		Outcome.Stats = Source->GetStats();
	}
	Outcome.Seconds = FPlatformTime::Seconds() - StartSeconds;
	return Outcome;
}

bool ResolvePlayCheckFrameSelection(const FPlayCheckFrameSelection& Selection, const IPlayCheckFrameSource& Source, const int32 MaxFrames,
	TArray<int32>& OutFrames, FString& OutError)
{
	using namespace PlayCheckStillsPrivate;
	OutFrames.Reset();
	const TArray<FPlayCheckSourceFrame>& Frames = Source.GetFrames();
	check(!Frames.IsEmpty());
	const double EndSeconds = Frames.Last().TimeSeconds + Frames.Last().DurationSeconds;
	TSet<int32> Chosen;
	for (const int32 Frame : Selection.Frames)
	{
		if (!Frames.IsValidIndex(Frame))
		{
			OutError = FString::Printf(TEXT("the recording has no frame %d; it holds frames 0..%d"), Frame, Frames.Num() - 1);
			return false;
		}
		Chosen.Add(Frame);
	}
	for (const double Seconds : Selection.Times)
	{
		const int32 Frame = IsUsableSeconds(Seconds) ? Source.FindFrameAt(Seconds) : INDEX_NONE;
		if (Frame == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("the recording shows no frame at %g s; its %d frames run from 0 to %.3f s"), Seconds, Frames.Num(), EndSeconds);
			return false;
		}
		Chosen.Add(Frame);
	}
	// A range on its own takes every frame of it.
	const int32 Every = Selection.Every > 0 ? Selection.Every : (Selection.FromSeconds.IsSet() || Selection.ToSeconds.IsSet()) ? 1 : 0;
	if (Every > 0)
	{
		int32 First = 0;
		int32 Last = 0;
		if (!ResolveRange(Source, Selection.FromSeconds, Selection.ToSeconds, First, Last, OutError))
		{
			return false;
		}
		if ((Last - First) / Every + 1 > MaxFrames)
		{
			OutError = FString::Printf(TEXT("every %d frame(s) of frames %d..%d is %d stills, more than the %d one call takes; raise Every or narrow the range"),
				Every, First, Last, (Last - First) / Every + 1, MaxFrames);
			return false;
		}
		for (int32 Frame = First; Frame <= Last; Frame += Every)
		{
			Chosen.Add(Frame);
		}
	}
	if (Chosen.IsEmpty())
	{
		OutError = TEXT("no frame is selected; give Frames, Times, or Every with an optional FromSeconds..ToSeconds range");
		return false;
	}
	if (Chosen.Num() > MaxFrames)
	{
		OutError = FString::Printf(TEXT("%d stills are selected, more than the %d one call takes"), Chosen.Num(), MaxFrames);
		return false;
	}
	OutFrames = Chosen.Array();
	OutFrames.Sort();
	return true;
}

bool ChoosePlayCheckSheetFrames(const IPlayCheckFrameSource& Source, const TOptional<double>& FromSeconds, const TOptional<double>& ToSeconds,
	const int32 TileCount, TArray<int32>& OutFrames, FString& OutError)
{
	check(TileCount > 0);
	OutFrames.Reset();
	int32 First = 0;
	int32 Last = 0;
	if (!PlayCheckStillsPrivate::ResolveRange(Source, FromSeconds, ToSeconds, First, Last, OutError))
	{
		return false;
	}
	// Both ends of the range are tiles, and the rest are spaced evenly between them.
	const int32 FrameCount = Last - First + 1;
	const int32 Tiles = FMath::Min(TileCount, FrameCount);
	for (int32 Tile = 0; Tile < Tiles; ++Tile)
	{
		OutFrames.Add(Tiles == 1 ? First : First + static_cast<int32>((static_cast<int64>(Tile) * (FrameCount - 1) + (Tiles - 1) / 2) / (Tiles - 1)));
	}
	return true;
}

struct FPlayCheckStills::FPending
{
	UE::Tasks::FTask Task;
	// Game thread: hands the call's result to its future.
	TUniqueFunction<void()> Complete;
};

FPlayCheckStills::FPlayCheckStills()
	: Pipe(TEXT("PlayCheckStills"))
	, bCancelRequested(MakeShared<std::atomic<bool>>(false))
{
}

FPlayCheckStills::~FPlayCheckStills()
{
	Shutdown();
}

// One call's work, on the thread it is run on: bCancel is checked before the recording is opened and between frames.
static FPlayCheckStillsResult ExtractStillsNow(const FPlayCheckStillsRequest& Request, IImageWrapperModule& ImageWrapperModule,
	const std::atomic<bool>* const bCancel)
{
	using namespace PlayCheckStillsPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckStills_Extract);
	FPlayCheckStillsResult Result;
	if (IsCancelled(bCancel))
	{
		Result.Error = ShuttingDownError;
		return Result;
	}
	TUniquePtr<IPlayCheckFrameSource> Frames;
	TArray<int32> Selected;
	if (!OpenRecording(Request.Run, Request.Player, Frames, Result.Source, Result.Error)
		|| !ResolvePlayCheckFrameSelection(Request.Selection, *Frames, FPlayCheckStills::MaxStillsPerCall, Selected, Result.Error))
	{
		return Result;
	}
	Result.OutputDirectory = Result.Source.Directory / StillsFolderName;
	Result.IndexPath = Result.OutputDirectory / MakeIndexFilename(Result.Source);
	if (!IFileManager::Get().MakeDirectory(*Result.OutputDirectory, /*Tree=*/true))
	{
		Result.Error = FString::Printf(TEXT("could not create %s"), *Result.OutputDirectory);
		return Result;
	}

	const double StartSeconds = FPlatformTime::Seconds();
	const FString Prefix = MakeFilePrefix(Result.Source);
	TArray<FString> Paths;
	for (const int32 Frame : Selected)
	{
		Paths.Add(Result.OutputDirectory / FString::Printf(TEXT("%s_mp4_%05d.png"), *Prefix, Frame));
	}
	FPlayCheckFramePngsOutcome Pngs;
	WritePlayCheckFramePngs(*Frames, Selected, Paths, ImageWrapperModule, bCancel, Pngs);
	for (int32 Place = 0; Place < (Pngs.bCancelled ? Pngs.FirstNotReached : Selected.Num()); ++Place)
	{
		if (!Pngs.NotDecoded.Contains(Place) && !Pngs.NotWritten.Contains(Place))
		{
			Result.Stills.Add_GetRef(MakeStill(Frames->GetFrames()[Selected[Place]], Result.Source.Directory)).PngPath = Paths[Place];
		}
	}
	Result.Error = Pngs.bCancelled ? FString(ShuttingDownError) : Pngs.DecodeError;
	if (!Pngs.NotWritten.IsEmpty())
	{
		const FString WriteError = FString::Printf(TEXT("could not write %d still(s), the first %s"), Pngs.NotWritten.Num(), *Paths[Pngs.NotWritten[0]]);
		Result.Error = Result.Error.IsEmpty() ? WriteError : Result.Error + TEXT("; ") + WriteError;
	}

	TArray<TSharedPtr<FJsonValue>> Entries;
	for (const FPlayCheckStill& Still : Result.Stills)
	{
		const TSharedRef<FJsonObject> Entry = MakeFrameEntry(Frames->GetFrames()[Still.Mp4Frame]);
		Entry->SetStringField(TEXT("file"), FPaths::GetCleanFilename(Still.PngPath));
		Entries.Add(MakeShared<FJsonValueObject>(Entry));
	}
	FString IndexError;
	if (!Entries.IsEmpty() && !WriteIndex(Result.IndexPath, Result.Source, Entries, TArray<TSharedPtr<FJsonValue>>(), IndexError))
	{
		Result.Error = Result.Error.IsEmpty() ? IndexError : Result.Error + TEXT("; ") + IndexError;
	}
	const FPlayCheckFrameSourceStats Stats = Frames->GetStats();
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckStills: %d of %d selected still(s) of %ls written to %ls in %.2f s (%d frames decoded, %d seeks of which %d refused, %d restarts)%ls%ls",
		Result.Stills.Num(), Selected.Num(), *Result.Source.Mp4Path, *Result.OutputDirectory, FPlatformTime::Seconds() - StartSeconds,
		Stats.FramesDecoded, Stats.Seeks, Stats.SeeksRefused, Stats.Restarts, Result.Error.IsEmpty() ? TEXT("") : TEXT(" -- "), *Result.Error);
	return Result;
}

// AtlasOrNull is the label font; null draws the built-in one.
static FPlayCheckContactSheetResult MakeContactSheetNow(const FPlayCheckContactSheetRequest& Request, IImageWrapperModule& ImageWrapperModule,
	const FPlayCheckGlyphAtlas* const AtlasOrNull, const std::atomic<bool>* const bCancel)
{
	using namespace PlayCheckStillsPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckStills_Sheet);
	FPlayCheckContactSheetResult Result;
	if (Request.Columns < 1 || Request.Columns > FPlayCheckStills::MaxGridSide || Request.Rows < 1 || Request.Rows > FPlayCheckStills::MaxGridSide)
	{
		Result.Error = FString::Printf(TEXT("a %dx%d grid is out of range; Columns and Rows are each 1..%d"), Request.Columns, Request.Rows,
			FPlayCheckStills::MaxGridSide);
		return Result;
	}
	if (IsCancelled(bCancel))
	{
		Result.Error = ShuttingDownError;
		return Result;
	}
	TUniquePtr<IPlayCheckFrameSource> Frames;
	TArray<int32> Selected;
	if (!OpenRecording(Request.Run, Request.Player, Frames, Result.Source, Result.Error)
		|| !ChoosePlayCheckSheetFrames(*Frames, Request.FromSeconds, Request.ToSeconds, Request.Columns * Request.Rows, Selected, Result.Error))
	{
		return Result;
	}
	const FString OutputDirectory = Result.Source.Directory / StillsFolderName;
	if (!IFileManager::Get().MakeDirectory(*OutputDirectory, /*Tree=*/true))
	{
		Result.Error = FString::Printf(TEXT("could not create %s"), *OutputDirectory);
		return Result;
	}

	// Each frame is fitted inside the tile box with its shape kept, so the box is an upper bound on the tile.
	const FIntPoint FrameSize = Result.Source.FrameSize;
	const double FitScale = FMath::Min(static_cast<double>(SheetTileWidth) / FrameSize.X, static_cast<double>(SheetTileHeight) / FrameSize.Y);
	const FIntPoint TileSize(FMath::Max(1, FMath::RoundToInt(FrameSize.X * FitScale)), FMath::Max(1, FMath::RoundToInt(FrameSize.Y * FitScale)));
	const int32 RowsUsed = FMath::DivideAndRoundUp(Selected.Num(), Request.Columns);
	const FIntPoint SheetSize(Request.Columns * TileSize.X, RowsUsed * TileSize.Y);
	TArray<FColor> SheetPixels;
	SheetPixels.Init(FColor::Black, SheetSize.X * SheetSize.Y);
	const int32 LabelScale = FMath::Clamp(TileSize.X / 140, 1, 4);
	const int32 LabelLineAdvance = (PlayCheckTimecodeFont::GlyphHeight + 3) * LabelScale;
	TArray<FColor> FramePixels;
	TArray<FColor> TilePixels;
	TArray<TSharedPtr<FJsonValue>> TileEntries;
	for (int32 Tile = 0; Tile < Selected.Num(); ++Tile)
	{
		if (IsCancelled(bCancel))
		{
			Result.Error = ShuttingDownError;
			return Result;
		}
		const FPlayCheckSourceFrame& Frame = Frames->GetFrames()[Selected[Tile]];
		if (!Frames->ReadFrame(Frame.Index, FramePixels, Result.Error))
		{
			return Result;
		}
		TilePixels.SetNumUninitialized(TileSize.X * TileSize.Y);
		FImageCore::ResizeImage(FImageView(FramePixels.GetData(), FrameSize.X, FrameSize.Y, EGammaSpace::sRGB),
			FImageView(TilePixels.GetData(), TileSize.X, TileSize.Y, EGammaSpace::sRGB));
		FPlayCheckStill Still = MakeStill(Frame, Result.Source.Directory);
		PlayCheckTimecodeFont::DrawText(TilePixels, TileSize.X, TileSize.Y, LabelScale, LabelScale,
			FString::Printf(TEXT("F%05d %.3fS"), Frame.Index, Frame.TimeSeconds), LabelScale, AtlasOrNull);
		if (Still.WorldElapsedTime >= 0.0)
		{
			PlayCheckTimecodeFont::DrawText(TilePixels, TileSize.X, TileSize.Y, LabelScale, LabelScale + LabelLineAdvance,
				FString::Printf(TEXT("WORLD %.3fS"), Still.WorldElapsedTime), LabelScale, AtlasOrNull);
		}
		const FIntPoint Origin((Tile % Request.Columns) * TileSize.X, (Tile / Request.Columns) * TileSize.Y);
		for (int32 Row = 0; Row < TileSize.Y; ++Row)
		{
			FMemory::Memcpy(&SheetPixels[(Origin.Y + Row) * SheetSize.X + Origin.X], &TilePixels[Row * TileSize.X], static_cast<SIZE_T>(TileSize.X) * sizeof(FColor));
		}
		TileEntries.Add(MakeShared<FJsonValueObject>(MakeFrameEntry(Frame)));
		Result.Tiles.Add(MoveTemp(Still));
	}

	const FString SheetPath = OutputDirectory / FString::Printf(TEXT("%s_mp4_sheet_%05d-%05d_%dx%d.png"), *MakeFilePrefix(Result.Source),
		Selected[0], Selected.Last(), Request.Columns, Request.Rows);
	if (!WritePng(ImageWrapperModule, SheetPath, SheetPixels, SheetSize))
	{
		Result.Error = FString::Printf(TEXT("could not write %s"), *SheetPath);
		Result.Tiles.Reset();
		return Result;
	}
	Result.PngPath = SheetPath;
	Result.Size = SheetSize;
	Result.Columns = Request.Columns;
	Result.Rows = RowsUsed;
	Result.TileSize = TileSize;
	Result.IndexPath = OutputDirectory / MakeIndexFilename(Result.Source);

	const TSharedRef<FJsonObject> SheetEntry = MakeShared<FJsonObject>();
	SheetEntry->SetStringField(TEXT("file"), FPaths::GetCleanFilename(SheetPath));
	SheetEntry->SetNumberField(TEXT("columns"), Result.Columns);
	SheetEntry->SetNumberField(TEXT("rows"), Result.Rows);
	SheetEntry->SetArrayField(TEXT("tile_size"), MakeSizeValues(TileSize));
	// Row by row from the top left.
	SheetEntry->SetArrayField(TEXT("tiles"), TileEntries);
	TArray<TSharedPtr<FJsonValue>> SheetEntries;
	SheetEntries.Add(MakeShared<FJsonValueObject>(SheetEntry));
	if (!WriteIndex(Result.IndexPath, Result.Source, TArray<TSharedPtr<FJsonValue>>(), SheetEntries, Result.Error))
	{
		return Result;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckStills: contact sheet %ls written -- %d tile(s) of %dx%d from frames %d..%d of %ls",
		*SheetPath, Result.Tiles.Num(), TileSize.X, TileSize.Y, Selected[0], Selected.Last(), *Result.Source.Mp4Path);
	return Result;
}

template <typename ResultType, typename MakeWorkType>
TFuture<ResultType> FPlayCheckStills::Enqueue(const TCHAR* const What, const FString& Run, MakeWorkType&& MakeWork)
{
	check(IsInGameThread());
	ResultType Refused;
	if (bShutDown)
	{
		Refused.Error = PlayCheckStillsPrivate::ShuttingDownError;
	}
	else if (Pending.Num() >= MaxPending)
	{
		Refused.Error = FString::Printf(TEXT("%d stills calls are already waiting; wait for one to finish"), Pending.Num());
	}
	if (!Refused.Error.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckStills: %ls of %ls refused -- %ls", What, *Run, *Refused.Error);
		return MakeFulfilledPromise<ResultType>(MoveTemp(Refused)).GetFuture();
	}
	const TSharedRef<ResultType, ESPMode::ThreadSafe> Result = MakeShared<ResultType, ESPMode::ThreadSafe>();
	const TSharedRef<TPromise<ResultType>> Promise = MakeShared<TPromise<ResultType>>();
	FPending& Call = *Pending.Add_GetRef(MakeUnique<FPending>());
	Call.Task = Pipe.Launch(UE_SOURCE_LOCATION,
		[Result, Work = MakeWork(), bCancel = bCancelRequested]()
		{
			*Result = Work(&bCancel.Get());
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	Call.Complete = [Result, Promise]()
	{
		Promise->SetValue(MoveTemp(*Result));
	};
	return Promise->GetFuture();
}

TFuture<FPlayCheckStillsResult> FPlayCheckStills::ExtractStills(const FPlayCheckStillsRequest& Request)
{
	return Enqueue<FPlayCheckStillsResult>(TEXT("stills"), Request.Run, [&Request]()
	{
		IImageWrapperModule* const ImageWrapperModule = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
		return [Request, ImageWrapperModule](const std::atomic<bool>* const bCancel)
		{
			return ExtractStillsNow(Request, *ImageWrapperModule, bCancel);
		};
	});
}

TFuture<FPlayCheckContactSheetResult> FPlayCheckStills::MakeContactSheet(const FPlayCheckContactSheetRequest& Request)
{
	return Enqueue<FPlayCheckContactSheetResult>(TEXT("contact sheet"), Request.Run, [&Request]()
	{
		IImageWrapperModule* const ImageWrapperModule = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
		// Built on the game thread, read on the worker; null where nothing renders text, which draws the built-in font.
		const TSharedPtr<const FPlayCheckGlyphAtlas> Atlas = FPlayCheckGlyphAtlas::GetOrBuild(PlayCheckTimecodeFont::GlyphWidth + 1, PlayCheckTimecodeFont::GlyphHeight + 3);
		return [Request, ImageWrapperModule, Atlas](const std::atomic<bool>* const bCancel)
		{
			return MakeContactSheetNow(Request, *ImageWrapperModule, Atlas.Get(), bCancel);
		};
	});
}

void FPlayCheckStills::Tick()
{
	check(IsInGameThread());
	// The pipe runs calls in the order they were made, so the first one not finished holds back none that is.
	while (!Pending.IsEmpty() && Pending[0]->Task.IsCompleted())
	{
		// Taken out first: a continuation may make another call.
		const TUniquePtr<FPending> Call = MoveTemp(Pending[0]);
		Pending.RemoveAt(0);
		Call->Complete();
	}
}

void FPlayCheckStills::Shutdown()
{
	bShutDown = true;
	bCancelRequested->store(true, std::memory_order_relaxed);
	while (!Pending.IsEmpty())
	{
		const TUniquePtr<FPending> Call = MoveTemp(Pending[0]);
		Pending.RemoveAt(0);
		// The flag is set: a call that Wait() runs on this thread returns before it opens its recording.
		Call->Task.Wait();
		Call->Complete();
	}
}
