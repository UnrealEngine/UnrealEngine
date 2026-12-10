// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckFrameSource.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Decoder.h"

#include "Algo/BinarySearch.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

int32 IPlayCheckFrameSource::FindFrameAt(const double Seconds) const
{
	const TArray<FPlayCheckSourceFrame>& Frames = GetFrames();
	// A frame's start read to three decimals, as a sheet label prints it, must name that frame: a time up to half a
	// millisecond before a start counts as at it.
	constexpr double StartSlackSeconds = 0.0005 + 1.0e-6;
	const int32 After = Algo::UpperBoundBy(Frames, Seconds + StartSlackSeconds, &FPlayCheckSourceFrame::TimeSeconds);
	if (Seconds < 0.0 || After <= 0)
	{
		return INDEX_NONE;
	}
	if (After < Frames.Num())
	{
		return After - 1;
	}
	// The last frame is shown until it ends, and at its own start whatever duration the file gives it.
	const FPlayCheckSourceFrame& Last = Frames[After - 1];
	return Seconds < Last.TimeSeconds + FMath::Max(Last.DurationSeconds, StartSlackSeconds) ? After - 1 : INDEX_NONE;
}

bool IsPlayCheckRunFileName(const FString& Name)
{
	if (Name.Replace(TEXT("."), TEXT("")).TrimStartAndEnd().IsEmpty())
	{
		return false;
	}
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		if (Name[Index] < 32 || FCString::Strchr(TEXT("%<>:\"/\\|?*"), Name[Index]) != nullptr)
		{
			return false;
		}
	}
	return true;
}

namespace PlayCheckFrameSourcePrivate
{
	// The mp4 decoder behind the frame interface: frames are the samples its fragment boxes list, and a decoded frame is
	// placed among them by counting from the start, or after a seek by its presentation time.
	class FMp4FrameSource final : public IPlayCheckFrameSource
	{
	public:
		virtual ~FMp4FrameSource() override
		{
			UE_LOGF(LogPlayCheck, Log,
				"FPlayCheckFrameSource: closing %ls -- %d frame(s) handed out, %d decoded, %d seek(s) of which %d refused, %d restart(s)%ls%ls",
				*Path, Stats.FramesRead, Stats.FramesDecoded, Stats.Seeks, Stats.SeeksRefused, Stats.Restarts,
				bSeekUnusable ? TEXT(", seeking found unusable") : TEXT(""), FirstFailure.IsEmpty() ? TEXT("") : TEXT(", failed"));
			Decoder.Close();
		}

		bool Open(const FString& Mp4Path, const TArray<TSharedPtr<FJsonObject>>& Rows, const FIntPoint PictureSize, FString& OutNote, FString& OutError)
		{
			Path = Mp4Path;
			// A reader holding a recording open could stop its writer publishing it.
			if (IFileManager::Get().FileExists(*Path) && !TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)).IsValid())
			{
				OutError = FString::Printf(TEXT("%s cannot be opened for reading; it may be open for writing, by a capture that has not ended: read it once it has"), *Path);
				return false;
			}
			if (!Decoder.Open(Path, OutError))
			{
				return false;
			}
			Samples = Decoder.GetSamples();
			if (Samples.IsEmpty())
			{
				OutError = !Decoder.GetSamplesRefusal().IsEmpty() ? Decoder.GetSamplesRefusal()
					: FString::Printf(TEXT("%s holds no whole fragment of frames (it is not a fragmented mp4, or it was cut short inside its first fragment)"), *Path);
				return false;
			}
			// A decoder may count its times from 0 whatever the file's first is; frames are matched to samples by time.
			if (Samples[0].TimeHns != 0)
			{
				OutError = FString::Printf(TEXT("%s: its first frame is timed at %.4f s; a recording timed from 0 is expected"),
					*Path, static_cast<double>(Samples[0].TimeHns) / 1.0e7);
				return false;
			}
			DecodedSize = FIntPoint(Decoder.GetWidth(), Decoder.GetHeight());
			// The encoder pads an odd side with one repeated pixel; the picture is what was filmed.
			const FIntPoint PaddedPicture(PictureSize.X + (PictureSize.X & 1), PictureSize.Y + (PictureSize.Y & 1));
			FrameSize = PictureSize.X > 0 && PictureSize.Y > 0 && PaddedPicture == DecodedSize ? PictureSize : DecodedSize;

			Frames.Reserve(Samples.Num());
			for (int32 Index = 0; Index < Samples.Num(); ++Index)
			{
				FPlayCheckSourceFrame& Frame = Frames.AddDefaulted_GetRef();
				Frame.Index = Index;
				Frame.TimeSeconds = static_cast<double>(Samples[Index].TimeHns) / 1.0e7;
				Frame.DurationSeconds = static_cast<double>(Samples[Index].DurationHns) / 1.0e7;
			}
			JoinRows(Rows, OutNote);
			return true;
		}

		virtual FIntPoint GetFrameSize() const override { return FrameSize; }
		virtual const TArray<FPlayCheckSourceFrame>& GetFrames() const override { return Frames; }
		virtual const TCHAR* GetPixelFormatName() const override { return TEXT("h264_420"); }
		virtual FPlayCheckFrameSourceStats GetStats() const override { return Stats; }

		virtual bool ReadFrame(const int32 Index, TArray<FColor>& OutPixels, FString& OutError) override
		{
			if (!FirstFailure.IsEmpty())
			{
				OutError = FirstFailure;
				return false;
			}
			if (!Samples.IsValidIndex(Index))
			{
				OutError = FString::Printf(TEXT("%s has no frame %d (it holds frames 0..%d)"), *Path, Index, Samples.Num() - 1);
				return false;
			}
			if (!Decode(Index, OutPixels, OutError))
			{
				// The decoder's place among the frames is no longer known.
				FirstFailure = OutError;
				return false;
			}
			CropToPicture(OutPixels);
			++Stats.FramesRead;
			return true;
		}

	private:
		enum class ESeek : uint8
		{
			// The decoder is at a known frame at or before the one asked for.
			Landed,
			// Media Foundation took no seek to that time; what it had queued may be gone.
			Refused,
			// The seek was taken and the frame after it could not be placed.
			Lost,
		};

		static bool ReadFrameNumber(const FJsonObject& Row, int32& OutNumber)
		{
			double Number = 0.0;
			if (!Row.TryGetNumberField(TEXT("mp4_frame"), Number) || Number < 0.0 || Number > static_cast<double>(MAX_int32)
				|| Number != FMath::FloorToDouble(Number))
			{
				return false;
			}
			OutNumber = static_cast<int32>(Number);
			return true;
		}

		// Each row joins the frame its mp4_frame names; rows written before that field are in the mp4's order.
		void JoinRows(const TArray<TSharedPtr<FJsonObject>>& Rows, FString& OutNote)
		{
			if (Rows.IsEmpty())
			{
				return;
			}
			const bool bNumbered = Rows.ContainsByPredicate([](const TSharedPtr<FJsonObject>& Row)
			{
				int32 Number = INDEX_NONE;
				return Row.IsValid() && ReadFrameNumber(*Row, Number);
			});
			int32 Joined = 0;
			int32 LeftOut = 0;
			for (int32 Position = 0; Position < Rows.Num(); ++Position)
			{
				if (!Rows[Position].IsValid())
				{
					continue;
				}
				int32 Number = Position;
				if ((bNumbered && !ReadFrameNumber(*Rows[Position], Number)) || !Frames.IsValidIndex(Number) || Frames[Number].Row.IsValid())
				{
					++LeftOut;
				}
				else
				{
					Frames[Number].Row = Rows[Position];
					++Joined;
				}
			}

			TArray<FString> Notes;
			if (!bNumbered)
			{
				Notes.Add(TEXT("the run's rows carry no mp4_frame, so they are joined to the mp4's frames in the order listed"));
			}
			if (LeftOut > 0)
			{
				Notes.Add(FString::Printf(TEXT("%d row(s) are left out: each has no mp4_frame, one past the mp4's %d frames, or one another row has"), LeftOut, Frames.Num()));
			}
			if (Joined < Frames.Num())
			{
				Notes.Add(FString::Printf(TEXT("%d of the mp4's %d frames have no row"), Frames.Num() - Joined, Frames.Num()));
			}
			if (!Notes.IsEmpty())
			{
				OutNote = FString::Join(Notes, TEXT("; "));
			}
		}

		int64 GetTimeTolerance(const int32 Index) const
		{
			return FMath::Max<int64>(Samples[Index].DurationHns / 2, 5000);
		}

		// The first frame of the fragment holding Index, which a seek to Index starts decoding at.
		int32 FindFragmentStart(int32 Index) const
		{
			while (Index > 0 && !Samples[Index].bFragmentStart)
			{
				--Index;
			}
			return Index;
		}

		bool Decode(const int32 Index, TArray<FColor>& OutPixels, FString& OutError)
		{
			bool bReadIndex = false;
			if (!MoveBefore(Index, OutPixels, bReadIndex, OutError) || (!bReadIndex && !ReadForwardTo(Index, &OutPixels, OutError)))
			{
				return false;
			}
			if (FIntPoint(Decoder.GetWidth(), Decoder.GetHeight()) != DecodedSize)
			{
				OutError = FString::Printf(TEXT("%s: its picture changes size from %dx%d to %dx%d by frame %d; a recording of one size is expected"),
					*Path, DecodedSize.X, DecodedSize.Y, Decoder.GetWidth(), Decoder.GetHeight(), Index);
				return false;
			}
			return true;
		}

		// Leaves the decoder at or before Index, by a seek where that decodes less than reading on. bOutReadIndex when the
		// seek's own frame was Index, now in OutPixels.
		bool MoveBefore(const int32 Index, TArray<FColor>& OutPixels, bool& bOutReadIndex, FString& OutError)
		{
			bOutReadIndex = false;
			const bool bAhead = Index >= NextIndex;
			bool bPlaceKnown = true;
			int32 Keyframe = FindFragmentStart(Index);
			while (!bSeekUnusable)
			{
				// Media Foundation refuses the start of a fragmented file's last fragment and every time after it, so
				// those frames are reached from the keyframe before.
				while (Keyframe > 0 && Samples[Keyframe].TimeHns >= SeekRefusedFromHns)
				{
					Keyframe = FindFragmentStart(Keyframe - 1);
				}
				if (bAhead && bPlaceKnown && Keyframe <= NextIndex)
				{
					return true;
				}
				const ESeek Seek = SeekTo(Keyframe, Index, OutPixels);
				if (Seek == ESeek::Landed)
				{
					bOutReadIndex = NextIndex == Index + 1;
					return true;
				}
				bPlaceKnown = false;
				if (Seek == ESeek::Refused && Keyframe > 0)
				{
					SeekRefusedFromHns = Samples[Keyframe].TimeHns;
				}
				else
				{
					bSeekUnusable = true;
					UE_LOGF(LogPlayCheck, Log, "FPlayCheckFrameSource: %ls cannot be seeked; frames behind the decoder are read from the start instead", *Path);
				}
			}
			return (bAhead && bPlaceKnown) || Restart(OutError);
		}

		// Decodes from NextIndex through Index, which is at or after it, copying out only Index's pixels.
		bool ReadForwardTo(const int32 Index, TArray<FColor>* const OutPixels, FString& OutError)
		{
			check(NextIndex <= Index);
			while (NextIndex <= Index)
			{
				double Seconds = 0.0;
				bool bEndOfStream = false;
				const bool bRead = NextIndex == Index && OutPixels != nullptr
					? Decoder.ReadNextFrame(*OutPixels, Seconds, bEndOfStream, OutError)
					: Decoder.SkipNextFrame(Seconds, bEndOfStream, OutError);
				if (!bRead)
				{
					return false;
				}
				if (bEndOfStream)
				{
					OutError = FString::Printf(TEXT("%s: the decoder reached the end after frame %d, though the file's fragments list %d frames"),
						*Path, NextIndex - 1, Samples.Num());
					return false;
				}
				++Stats.FramesDecoded;
				const int64 TimeHns = static_cast<int64>(Seconds * 1.0e7 + 0.5);
				// A frame the decoder dropped or repeated would shift every later frame onto its neighbour's row.
				if (FMath::Abs(TimeHns - Samples[NextIndex].TimeHns) > GetTimeTolerance(NextIndex))
				{
					OutError = FString::Printf(TEXT("%s: frame %d decoded with presentation time %.4f s where the file's fragments place it at %.4f s, so its frames cannot be told apart reliably"),
						*Path, NextIndex, static_cast<double>(TimeHns) / 1.0e7, static_cast<double>(Samples[NextIndex].TimeHns) / 1.0e7);
					return false;
				}
				++NextIndex;
			}
			return true;
		}

		// Seeks to Keyframe, a fragment's first frame at or before Index, and reads the frame after the seek into
		// OutPixels, placing it by its presentation time.
		ESeek SeekTo(const int32 Keyframe, const int32 Index, TArray<FColor>& OutPixels)
		{
			FString SeekError;
			++Stats.Seeks;
			// The middle of the keyframe's frame: a seek to its very start has gone to the keyframe before.
			if (!Decoder.Seek(static_cast<double>(Samples[Keyframe].TimeHns + Samples[Keyframe].DurationHns / 2) / 1.0e7, SeekError))
			{
				++Stats.SeeksRefused;
				UE_LOGF(LogPlayCheck, Log, "FPlayCheckFrameSource: no seek to frame %d of %ls (%ls)", Keyframe, *Path, *SeekError);
				return ESeek::Refused;
			}
			double Seconds = 0.0;
			bool bEndOfStream = false;
			if (!Decoder.ReadNextFrame(OutPixels, Seconds, bEndOfStream, SeekError) || bEndOfStream)
			{
				UE_LOGF(LogPlayCheck, Log, "FPlayCheckFrameSource: nothing could be read after a seek to frame %d of %ls (%ls)",
					Keyframe, *Path, SeekError.IsEmpty() ? TEXT("the seek ended the stream") : *SeekError);
				return ESeek::Lost;
			}
			++Stats.FramesDecoded;
			const int64 TimeHns = static_cast<int64>(Seconds * 1.0e7 + 0.5);
			const int32 After = Algo::UpperBoundBy(Samples, TimeHns, &FPlayCheckMp4Sample::TimeHns);
			int32 Landed = INDEX_NONE;
			for (const int32 Candidate : { After - 1, After })
			{
				if (Samples.IsValidIndex(Candidate) && FMath::Abs(Samples[Candidate].TimeHns - TimeHns) <= GetTimeTolerance(Candidate))
				{
					Landed = Candidate;
					break;
				}
			}
			if (Landed == INDEX_NONE || Landed > Index)
			{
				UE_LOGF(LogPlayCheck, Log, "FPlayCheckFrameSource: a seek to frame %d of %ls came back at %.4f s (frame %d)",
					Keyframe, *Path, static_cast<double>(TimeHns) / 1.0e7, Landed);
				return ESeek::Lost;
			}
			NextIndex = Landed + 1;
			return ESeek::Landed;
		}

		// Reopens the file, so the next frame decoded is frame 0.
		bool Restart(FString& OutError)
		{
			++Stats.Restarts;
			Decoder.Close();
			NextIndex = 0;
			if (!Decoder.Open(Path, OutError))
			{
				return false;
			}
			if (Decoder.GetSamples().Num() < Samples.Num())
			{
				OutError = FString::Printf(TEXT("%s changed while it was read: it held %d frames and now holds %d"), *Path, Samples.Num(), Decoder.GetSamples().Num());
				return false;
			}
			return true;
		}

		void CropToPicture(TArray<FColor>& Pixels) const
		{
			if (FrameSize == DecodedSize)
			{
				return;
			}
			for (int32 Row = 1; Row < FrameSize.Y; ++Row)
			{
				FMemory::Memmove(Pixels.GetData() + static_cast<int64>(Row) * FrameSize.X, Pixels.GetData() + static_cast<int64>(Row) * DecodedSize.X,
					static_cast<SIZE_T>(FrameSize.X) * sizeof(FColor));
			}
			Pixels.SetNum(FrameSize.X * FrameSize.Y, EAllowShrinking::No);
		}

		FPlayCheckMp4Decoder Decoder;
		FString Path;
		TArray<FPlayCheckMp4Sample> Samples;
		TArray<FPlayCheckSourceFrame> Frames;
		// What the decoder hands back, and the picture within it that callers are given.
		FIntPoint DecodedSize = FIntPoint::ZeroValue;
		FIntPoint FrameSize = FIntPoint::ZeroValue;
		// The frame the decoder hands back next.
		int32 NextIndex = 0;
		// The earliest time a seek was refused at; no seek is tried at or after it.
		int64 SeekRefusedFromHns = MAX_int64;
		// No seek can be trusted, so the only way back is from the start.
		bool bSeekUnusable = false;
		// Why the first read to fail did; every later read fails with it.
		FString FirstFailure;
		FPlayCheckFrameSourceStats Stats;
	};

	TSharedPtr<FJsonObject> LoadJsonObject(const FString& Path, FString& OutError)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = FString::Printf(TEXT("could not read %s"), *Path);
			return nullptr;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("%s is not a JSON object"), *Path);
			return nullptr;
		}
		return Root;
	}

	// One object per line; a line that does not parse fails the read, as its frame's row would be another frame's.
	bool LoadJsonLines(const FString& Path, TArray<TSharedPtr<FJsonObject>>& OutRows, FString& OutError)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = FString::Printf(TEXT("could not read %s"), *Path);
			return false;
		}
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, /*bCullEmpty=*/true);
		OutRows.Reserve(Lines.Num());
		for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
		{
			TSharedPtr<FJsonObject> Row;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Lines[LineIndex]);
			if (!FJsonSerializer::Deserialize(Reader, Row) || !Row.IsValid())
			{
				OutError = FString::Printf(TEXT("line %d of %s is not a JSON object"), LineIndex + 1, *Path);
				OutRows.Reset();
				return false;
			}
			OutRows.Add(MoveTemp(Row));
		}
		return true;
	}

	// A manifest's names are joined to its folder, so one that is more than a name would be read or written outside the
	// run. An absent name is the caller's to handle.
	bool CheckManifestName(const FString& Directory, const TCHAR* const Field, const FString& Name, FString& OutError)
	{
		if (Name.IsEmpty() || IsPlayCheckRunFileName(Name))
		{
			return true;
		}
		OutError = FString::Printf(TEXT("%s/manifest.json's %s \"%s\" is not a single file or folder name inside the run's folder; a capture never writes one like it"),
			*Directory, Field, *Name);
		return false;
	}

	// A run directory's client folders by player number, as its top-level manifest's clients[] lists them.
	bool FindClientFolders(const FString& RunDirectory, const FJsonObject& RunManifest, TMap<int32, FString>& OutFolders, FString& OutError)
	{
		const TArray<TSharedPtr<FJsonValue>>* Clients = nullptr;
		if (RunManifest.TryGetArrayField(TEXT("clients"), Clients))
		{
			for (const TSharedPtr<FJsonValue>& ClientValue : *Clients)
			{
				const TSharedPtr<FJsonObject>* Client = nullptr;
				int32 Number = INDEX_NONE;
				FString Folder;
				if (ClientValue.IsValid() && ClientValue->TryGetObject(Client) && (*Client)->TryGetNumberField(TEXT("number"), Number)
					&& (*Client)->TryGetStringField(TEXT("directory"), Folder) && !Folder.IsEmpty())
				{
					if (!CheckManifestName(RunDirectory, TEXT("clients[].directory"), Folder, OutError))
					{
						return false;
					}
					OutFolders.Add(Number, RunDirectory / Folder);
				}
			}
		}
		return true;
	}

	FString DescribePlayers(const TMap<int32, FString>& Folders)
	{
		TArray<int32> Numbers;
		Folders.GetKeys(Numbers);
		Numbers.Sort();
		return FString::JoinBy(Numbers, TEXT(", "), [](const int32 Number) { return FString::FromInt(Number); });
	}

	TOptional<FIntPoint> ReadSize(const FJsonObject& Object, const TCHAR* const Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		double Width = 0.0;
		double Height = 0.0;
		if (!Object.TryGetArrayField(Field, Values) || Values->Num() != 2 || !(*Values)[0].IsValid() || !(*Values)[1].IsValid()
			|| !(*Values)[0]->TryGetNumber(Width) || !(*Values)[1]->TryGetNumber(Height) || Width < 1.0 || Height < 1.0
			|| Width > static_cast<double>(MAX_int16) || Height > static_cast<double>(MAX_int16))
		{
			return {};
		}
		return FIntPoint(FMath::RoundToInt32(Width), FMath::RoundToInt32(Height));
	}

	// The rows the client manifest in Directory records for its mp4's frames.
	bool ReadRows(const FString& Directory, const FJsonObject& Manifest, FPlayCheckRecording& OutRecording, FString& OutError)
	{
		FString IndexName;
		if (Manifest.TryGetStringField(TEXT("mp4_frames_path"), IndexName) && !IndexName.IsEmpty())
		{
			if (!CheckManifestName(Directory, TEXT("mp4_frames_path"), IndexName, OutError))
			{
				return false;
			}
			FString IndexError;
			if (LoadJsonLines(Directory / IndexName, OutRecording.Rows, IndexError))
			{
				OutRecording.RowSource = TEXT("mp4_frames");
			}
			else
			{
				OutRecording.Note = FString::Printf(TEXT("no rows: %s"), *IndexError);
			}
			return true;
		}
		// A row whose frame did not reach a Fixed or Dilation run's mp4 says so with a null mp4_frame.
		FString Mp4Status;
		const TArray<TSharedPtr<FJsonValue>>* Timings = nullptr;
		if ((OutRecording.TimingMode == TEXT("fixed") || OutRecording.TimingMode == TEXT("dilation"))
			&& Manifest.TryGetStringField(TEXT("mp4_status"), Mp4Status) && Mp4Status == TEXT("ok")
			&& Manifest.TryGetArrayField(TEXT("frame_timings"), Timings))
		{
			for (const TSharedPtr<FJsonValue>& TimingValue : *Timings)
			{
				const TSharedPtr<FJsonObject>* Timing = nullptr;
				if (!TimingValue.IsValid() || !TimingValue->TryGetObject(Timing))
				{
					continue;
				}
				const TSharedPtr<FJsonValue> Mp4Frame = (*Timing)->TryGetField(TEXT("mp4_frame"));
				if (!Mp4Frame.IsValid() || !Mp4Frame->IsNull())
				{
					OutRecording.Rows.Add(*Timing);
				}
			}
			OutRecording.RowSource = OutRecording.Rows.IsEmpty() ? FString() : FString(TEXT("frame_timings"));
		}
		return true;
	}
}

bool ReadPlayCheckRecording(const FString& RunPath, const int32 Player, FPlayCheckRecording& OutRecording, FString& OutError)
{
	using namespace PlayCheckFrameSourcePrivate;
	OutRecording = FPlayCheckRecording();
	IFileManager& Files = IFileManager::Get();
	FString Path = RunPath;
	FPaths::NormalizeFilename(Path);
	while (Path.EndsWith(TEXT("/")))
	{
		Path.LeftChopInline(1);
	}

	FString NamedMp4;
	FString Directory;
	if (Files.FileExists(*Path))
	{
		if (!Path.EndsWith(TEXT(".mp4"), ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("%s is a file that is not an .mp4; name a run directory, one client_<N> folder of it, or an .mp4"), *Path);
			return false;
		}
		NamedMp4 = Path;
		Directory = FPaths::GetPath(Path);
	}
	else if (Files.DirectoryExists(*Path))
	{
		Directory = Path;
	}
	else
	{
		OutError = FString::Printf(TEXT("%s does not exist"), *Path);
		return false;
	}

	const auto LoadManifest = [&Files, &OutError](const FString& InDirectory, TSharedPtr<FJsonObject>& OutManifest) -> bool
	{
		OutManifest.Reset();
		const FString ManifestPath = InDirectory / TEXT("manifest.json");
		if (!Files.FileExists(*ManifestPath))
		{
			return true;
		}
		OutManifest = LoadJsonObject(ManifestPath, OutError);
		return OutManifest.IsValid();
	};
	TSharedPtr<FJsonObject> Manifest;
	if (!LoadManifest(Directory, Manifest))
	{
		return false;
	}

	// A run that filmed several players keeps each one's recording in its own folder.
	FString ManifestKind;
	const bool bRunOfSeveral = Manifest.IsValid() && Manifest->TryGetStringField(TEXT("manifest_kind"), ManifestKind) && ManifestKind == TEXT("multi_client");
	if (NamedMp4.IsEmpty())
	{
		TMap<int32, FString> Folders;
		if (bRunOfSeveral && !FindClientFolders(Directory, *Manifest, Folders, OutError))
		{
			return false;
		}
		if (bRunOfSeveral && Folders.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s/manifest.json lists no filmed player's folder"), *Directory);
			return false;
		}
		if (!Folders.IsEmpty())
		{
			const FString* Folder = nullptr;
			if (Player != INDEX_NONE)
			{
				Folder = Folders.Find(Player);
				if (Folder == nullptr)
				{
					OutError = FString::Printf(TEXT("%s filmed player(s) %s, not player %d"), *Directory, *DescribePlayers(Folders), Player);
					return false;
				}
			}
			else if (Folders.Num() == 1)
			{
				Folder = &Folders.CreateConstIterator().Value();
			}
			else
			{
				OutError = FString::Printf(TEXT("%s filmed players %s; name the one to read"), *Directory, *DescribePlayers(Folders));
				return false;
			}
			Directory = *Folder;
			if (!Files.DirectoryExists(*Directory))
			{
				OutError = FString::Printf(TEXT("the player's folder %s does not exist"), *Directory);
				return false;
			}
			if (!LoadManifest(Directory, Manifest))
			{
				return false;
			}
		}
	}
	else if (bRunOfSeveral)
	{
		// An mp4 beside a several-player run's own manifest has no rows of its own.
		Manifest.Reset();
	}

	OutRecording.Directory = Directory;
	const FString FolderName = FPaths::GetCleanFilename(Directory);
	if (FolderName.StartsWith(TEXT("client_")) && FolderName.RightChop(7).IsNumeric())
	{
		OutRecording.Player = FCString::Atoi(*FolderName.RightChop(7));
	}

	FString ManifestMp4Name;
	if (Manifest.IsValid())
	{
		Manifest->TryGetStringField(TEXT("tag"), OutRecording.Tag);
		Manifest->TryGetStringField(TEXT("run_timestamp"), OutRecording.RunTimestamp);
		Manifest->TryGetStringField(TEXT("timing_mode"), OutRecording.TimingMode);
		const TSharedPtr<FJsonObject>* FilmedPlayer = nullptr;
		if (Manifest->TryGetObjectField(TEXT("filmed_player"), FilmedPlayer))
		{
			(*FilmedPlayer)->TryGetNumberField(TEXT("number"), OutRecording.Player);
		}
		Manifest->TryGetStringField(TEXT("mp4_path"), ManifestMp4Name);
		OutRecording.PictureSize = ReadSize(*Manifest, TEXT("frame_size")).Get(FIntPoint::ZeroValue);
		// The tag and timestamp name the files written beside the recording; the mp4's name is read from the folder.
		if (!CheckManifestName(Directory, TEXT("tag"), OutRecording.Tag, OutError)
			|| !CheckManifestName(Directory, TEXT("run_timestamp"), OutRecording.RunTimestamp, OutError)
			|| !CheckManifestName(Directory, TEXT("mp4_path"), ManifestMp4Name, OutError))
		{
			return false;
		}
	}
	if (Player != INDEX_NONE && OutRecording.Player != INDEX_NONE && Player != OutRecording.Player)
	{
		OutError = FString::Printf(TEXT("%s holds player %d's recording, not player %d's"), *Directory, OutRecording.Player, Player);
		return false;
	}

	if (!NamedMp4.IsEmpty())
	{
		OutRecording.Mp4Path = NamedMp4;
	}
	else if (!ManifestMp4Name.IsEmpty() && Files.FileExists(*(Directory / ManifestMp4Name)))
	{
		OutRecording.Mp4Path = Directory / ManifestMp4Name;
	}
	else if (!Manifest.IsValid())
	{
		OutError = FString::Printf(TEXT("%s holds no manifest.json; name the .mp4 to read"), *Directory);
		return false;
	}
	else
	{
		// With no published mp4, a recording never published (cut short by a crash) may still hold footage.
		TArray<FString> Mp4Names;
		Files.FindFiles(Mp4Names, *(Directory / TEXT("*.mp4")), /*Files=*/true, /*Directories=*/false);
		Mp4Names.Sort();
		FString Mp4Status;
		Manifest->TryGetStringField(TEXT("mp4_status"), Mp4Status);
		OutError = FString::Printf(TEXT("the run in %s kept no mp4 (mp4_status %s)%s"), *Directory, Mp4Status.IsEmpty() ? TEXT("absent") : *Mp4Status,
			Mp4Names.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; name one of the other recordings there to read it: %s"), *FString::Join(Mp4Names, TEXT(", "))));
		return false;
	}

	// The manifest's rows describe the mp4 it names and no other file in the folder.
	if (Manifest.IsValid() && FPaths::GetCleanFilename(OutRecording.Mp4Path) == ManifestMp4Name)
	{
		return ReadRows(Directory, *Manifest, OutRecording, OutError);
	}
	OutRecording.bNoManifest = true;
	OutRecording.PictureSize = FIntPoint::ZeroValue;
	return true;
}

TArray<int32> FindPlayCheckRunPlayers(const FString& RunPath)
{
	using namespace PlayCheckFrameSourcePrivate;
	TMap<int32, FString> Folders;
	FString Error;
	const FString ManifestPath = RunPath / TEXT("manifest.json");
	const TSharedPtr<FJsonObject> Manifest = IFileManager::Get().FileExists(*ManifestPath) ? LoadJsonObject(ManifestPath, Error) : nullptr;
	if (Manifest.IsValid())
	{
		FindClientFolders(RunPath, *Manifest, Folders, Error);
	}
	TArray<int32> Players;
	Folders.GetKeys(Players);
	Players.Sort();
	return Players;
}

TUniquePtr<IPlayCheckFrameSource> OpenPlayCheckMp4FrameSource(const FString& Mp4Path, const TArray<TSharedPtr<FJsonObject>>& Rows, const FIntPoint PictureSize,
	FString& OutNote, FString& OutError)
{
	TUniquePtr<PlayCheckFrameSourcePrivate::FMp4FrameSource> Source = MakeUnique<PlayCheckFrameSourcePrivate::FMp4FrameSource>();
	if (!Source->Open(Mp4Path, Rows, PictureSize, OutNote, OutError))
	{
		return nullptr;
	}
	return Source;
}

TUniquePtr<IPlayCheckFrameSource> OpenPlayCheckFrameSource(const FPlayCheckRecording& Recording, FString& OutNote, FString& OutError)
{
	OutNote = Recording.Note;
	FString JoinNote;
	TUniquePtr<IPlayCheckFrameSource> Source = OpenPlayCheckMp4FrameSource(Recording.Mp4Path, Recording.Rows, Recording.PictureSize, JoinNote, OutError);
	if (Source.IsValid() && !JoinNote.IsEmpty())
	{
		OutNote = FString::Printf(TEXT("%s (%s)"), *JoinNote, *Recording.RowSource);
	}
	return Source;
}
