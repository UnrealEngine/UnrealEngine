// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoInternal.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Casts.h"
#include "ToolsetRegistry/ToolsetImage.h"
#include "MediaToolset.h"
#include "MediaToolsetInternal.h"
#include "Misc/Base64.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"
#include "ToolsetRegistry/ToolCallAsyncResultImageArray.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

namespace UE::MediaToolset::Private
{
	bool MakeSampleTimes(double Start, double End, double Duration, double FrameRate, int32 MaxFrames, TArray<double>& OutTimes, FString& OutError)
	{
		OutTimes.Reset();
		OutError.Reset();
		if (!FMath::IsFinite(Start) || !FMath::IsFinite(End))
		{
			OutError = TEXT("StartSeconds and EndSeconds must be finite.");
			return false;
		}
		const double ClampedStart = Duration > 0.0 ? FMath::Clamp(Start, 0.0, Duration) : FMath::Max(0.0, Start);
		const double ClampedEnd = Duration > 0.0 ? FMath::Clamp(End, 0.0, Duration) : FMath::Max(0.0, End);
		if (ClampedEnd <= ClampedStart)
		{
			OutError = End > Start ? TEXT("The requested range lies entirely outside the video.") : TEXT("EndSeconds must be greater than StartSeconds.");
			return false;
		}
		if (ClampedEnd >= static_cast<double>(MAX_int64) / 10000000.0)
		{
			OutError = TEXT("The requested time exceeds the supported timestamp range.");
			return false;
		}
		int32 Count = FMath::Clamp(MaxFrames, 1, 30);
		if (FrameRate > 0.0 && FMath::IsFinite(FrameRate))
		{
			const double TouchedFrames = FMath::CeilToDouble(ClampedEnd * FrameRate) - FMath::FloorToDouble(ClampedStart * FrameRate);
			Count = static_cast<int32>(FMath::Clamp(TouchedFrames, 1.0, static_cast<double>(Count)));
		}
		for (int32 Index = 0; Index < Count; ++Index)
		{
			OutTimes.Add(ClampedStart + (ClampedEnd - ClampedStart) * (Index + 0.5) / Count);
		}
		return true;
	}

	namespace
	{
		constexpr uint32 MakeBoxType(char A, char B, char C, char D)
		{
			return (static_cast<uint32>(static_cast<uint8>(A)) << 24)
				| (static_cast<uint32>(static_cast<uint8>(B)) << 16)
				| (static_cast<uint32>(static_cast<uint8>(C)) << 8)
				| static_cast<uint32>(static_cast<uint8>(D));
		}

		constexpr uint32 BoxMoov = MakeBoxType('m', 'o', 'o', 'v');
		constexpr uint32 BoxTrak = MakeBoxType('t', 'r', 'a', 'k');
		constexpr uint32 BoxMdia = MakeBoxType('m', 'd', 'i', 'a');
		constexpr uint32 BoxMdhd = MakeBoxType('m', 'd', 'h', 'd');
		constexpr uint32 BoxHdlr = MakeBoxType('h', 'd', 'l', 'r');
		constexpr uint32 BoxEdts = MakeBoxType('e', 'd', 't', 's');
		constexpr uint32 BoxElst = MakeBoxType('e', 'l', 's', 't');
		constexpr uint32 HandlerVideo = MakeBoxType('v', 'i', 'd', 'e');

		uint32 ReadBigEndian32(const uint8* Bytes)
		{
			return (static_cast<uint32>(Bytes[0]) << 24) | (static_cast<uint32>(Bytes[1]) << 16)
				| (static_cast<uint32>(Bytes[2]) << 8) | static_cast<uint32>(Bytes[3]);
		}

		uint64 ReadBigEndian64(const uint8* Bytes)
		{
			return (static_cast<uint64>(ReadBigEndian32(Bytes)) << 32)
				| static_cast<uint64>(ReadBigEndian32(Bytes + 4));
		}

		struct FBoxRange
		{
			int64 PayloadStart = 0;
			int64 PayloadEnd = 0;
		};

		bool ReadBytesAt(FArchive& Archive, int64 Position, uint8* Buffer, int64 Count)
		{
			if (Position < 0 || Count < 0 || Position + Count > Archive.TotalSize())
			{
				return false;
			}
			Archive.Seek(Position);
			Archive.Serialize(Buffer, Count);
			return !Archive.IsError();
		}

		/** BoxEnd is where the containing box stops, so a size running past it is rejected rather than read into a sibling's bytes. */
		bool ReadBoxHeader(FArchive& Archive, int64 Position, int64 BoxEnd, uint32& OutType, FBoxRange& OutPayload)
		{
			uint8 Header[16];
			if (BoxEnd - Position < 8 || !ReadBytesAt(Archive, Position, Header, 8))
			{
				return false;
			}

			uint64 Size = ReadBigEndian32(Header);
			OutType = ReadBigEndian32(Header + 4);
			int64 HeaderBytes = 8;
			if (Size == 1)
			{
				if (BoxEnd - Position < 16 || !ReadBytesAt(Archive, Position + 8, Header + 8, 8))
				{
					return false;
				}
				Size = ReadBigEndian64(Header + 8);
				HeaderBytes = 16;
			}
			else if (Size == 0)
			{
				// Runs to the end of its container, which is only legal for the last box.
				Size = static_cast<uint64>(BoxEnd - Position);
			}

			if (Size < static_cast<uint64>(HeaderBytes) || Size > static_cast<uint64>(BoxEnd - Position))
			{
				return false;
			}
			OutPayload.PayloadStart = Position + HeaderBytes;
			OutPayload.PayloadEnd = Position + static_cast<int64>(Size);
			return true;
		}

		bool FindChildBox(FArchive& Archive, FBoxRange Parent, uint32 WantedType, FBoxRange& OutPayload)
		{
			int64 Position = Parent.PayloadStart;
			while (Position < Parent.PayloadEnd)
			{
				uint32 Type = 0;
				FBoxRange Payload;
				if (!ReadBoxHeader(Archive, Position, Parent.PayloadEnd, Type, Payload))
				{
					return false;
				}
				if (Type == WantedType)
				{
					OutPayload = Payload;
					return true;
				}
				Position = Payload.PayloadEnd;
			}
			return false;
		}

		bool ReadFullBoxVersion(FArchive& Archive, FBoxRange Box, uint8& OutVersion)
		{
			uint8 Bytes[4];
			if (Box.PayloadEnd - Box.PayloadStart < 4 || !ReadBytesAt(Archive, Box.PayloadStart, Bytes, 4))
			{
				return false;
			}
			OutVersion = Bytes[0];
			return true;
		}

		/** Ticks per second of the track's own timeline, which is what elst counts in. */
		uint32 ReadMediaTimescale(FArchive& Archive, FBoxRange Mdhd)
		{
			uint8 Version = 0;
			if (!ReadFullBoxVersion(Archive, Mdhd, Version))
			{
				return 0;
			}
			// Creation and modification times precede it, and widen from 32 to 64 bits at v1.
			const int64 TimescaleOffset = Mdhd.PayloadStart + 4 + (Version == 1 ? 16 : 8);
			uint8 Bytes[4];
			if (Mdhd.PayloadEnd - TimescaleOffset < 4 || !ReadBytesAt(Archive, TimescaleOffset, Bytes, 4))
			{
				return 0;
			}
			return ReadBigEndian32(Bytes);
		}

		bool IsVideoHandler(FArchive& Archive, FBoxRange Hdlr)
		{
			// Version, flags and a pre_defined word precede the handler type.
			const int64 HandlerOffset = Hdlr.PayloadStart + 8;
			uint8 Bytes[4];
			if (Hdlr.PayloadEnd - HandlerOffset < 4 || !ReadBytesAt(Archive, HandlerOffset, Bytes, 4))
			{
				return false;
			}
			return ReadBigEndian32(Bytes) == HandlerVideo;
		}

		bool ReadFirstMediaEditTime(FArchive& Archive, FBoxRange Elst, int64& OutMediaTime)
		{
			uint8 Version = 0;
			if (!ReadFullBoxVersion(Archive, Elst, Version))
			{
				return false;
			}
			const int64 CountOffset = Elst.PayloadStart + 4;
			uint8 CountBytes[4];
			if (Elst.PayloadEnd - CountOffset < 4 || !ReadBytesAt(Archive, CountOffset, CountBytes, 4))
			{
				return false;
			}

			const uint32 EntryCount = ReadBigEndian32(CountBytes);
			const int64 EntryBytes = Version == 1 ? 20 : 12;
			int64 Position = CountOffset + 4;
			for (uint32 Index = 0; Index < EntryCount; ++Index)
			{
				uint8 Entry[20];
				if (Elst.PayloadEnd - Position < EntryBytes || !ReadBytesAt(Archive, Position, Entry, EntryBytes))
				{
					return false;
				}

				// A media_time of -1 is an empty edit: presentation time with no media behind
				// it, so it offsets nothing.
				const int64 MediaTime = Version == 1
					? static_cast<int64>(ReadBigEndian64(Entry + 8))
					: static_cast<int64>(static_cast<int32>(ReadBigEndian32(Entry + 4)));
				if (MediaTime >= 0)
				{
					OutMediaTime = MediaTime;
					return true;
				}
				Position += EntryBytes;
			}
			return false;
		}
	}

	double ReadMp4VideoPresentationOffsetSeconds(const FString& FilesystemPath)
	{
		TUniquePtr<FArchive> Archive(IFileManager::Get().CreateFileReader(*FilesystemPath));
		if (!Archive)
		{
			return 0.0;
		}

		const FBoxRange FileRange{0, Archive->TotalSize()};
		FBoxRange Moov;
		if (!FindChildBox(*Archive, FileRange, BoxMoov, Moov))
		{
			return 0.0;
		}

		int64 Position = Moov.PayloadStart;
		while (Position < Moov.PayloadEnd)
		{
			uint32 Type = 0;
			FBoxRange Trak;
			if (!ReadBoxHeader(*Archive, Position, Moov.PayloadEnd, Type, Trak))
			{
				return 0.0;
			}
			Position = Trak.PayloadEnd;

			FBoxRange Mdia;
			FBoxRange Hdlr;
			if (Type != BoxTrak
				|| !FindChildBox(*Archive, Trak, BoxMdia, Mdia)
				|| !FindChildBox(*Archive, Mdia, BoxHdlr, Hdlr)
				|| !IsVideoHandler(*Archive, Hdlr))
			{
				continue;
			}

			FBoxRange Edts;
			FBoxRange Elst;
			FBoxRange Mdhd;
			if (!FindChildBox(*Archive, Trak, BoxEdts, Edts)
				|| !FindChildBox(*Archive, Edts, BoxElst, Elst)
				|| !FindChildBox(*Archive, Mdia, BoxMdhd, Mdhd))
			{
				return 0.0;
			}

			const uint32 Timescale = ReadMediaTimescale(*Archive, Mdhd);
			int64 MediaTime = 0;
			if (Timescale == 0 || !ReadFirstMediaEditTime(*Archive, Elst, MediaTime))
			{
				return 0.0;
			}
			// Both values come from the file, and the reader converts this to ticks, where a
			// product beyond the integer domain is undefined rather than merely wrong.
			const double OffsetSeconds = static_cast<double>(MediaTime) / static_cast<double>(Timescale);
			return OffsetSeconds < static_cast<double>(MAX_int64) / 10000000.0 ? OffsetSeconds : 0.0;
		}
		return 0.0;
	}

	static const TCHAR* const VideoCanceledError = TEXT("Video read was canceled.");
	static const TCHAR* const VideoUnfinishedError = TEXT("The video operation stopped before it produced a result.");

	static bool EncodeFrame(
		FImage& Frame,
		int32 MaxEdge,
		double Time,
		FToolsetImage& OutImage,
		FString& OutError)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MediaToolset_EncodeFrame);
		const int32 Longest = FMath::Max(Frame.SizeX, Frame.SizeY);
		if (Longest > MaxEdge)
		{
			const double Scale = static_cast<double>(MaxEdge) / Longest;
			FImage Resized;
			FImageCore::ResizeImageAllocDest(Frame, Resized, FMath::Max(1, FMath::RoundToInt32(Frame.SizeX * Scale)), FMath::Max(1, FMath::RoundToInt32(Frame.SizeY * Scale)), Frame.Format, Frame.GammaSpace);
			Frame = MoveTemp(Resized);
		}
		// Looked up, not loaded: StartVideoRequest brought the module up on the game thread.
		IImageWrapperModule* ImageWrapper = FModuleManager::GetModulePtr<IImageWrapperModule>("ImageWrapper");
		TArray64<uint8> Encoded;
		if (!ImageWrapper || !ImageWrapper->CompressImage(Encoded, EImageFormat::JPEG, Frame, 90))
		{
			OutError = TEXT("The frame could not be JPEG-encoded.");
			return false;
		}
		OutImage.MimeType = TEXT("image/jpeg");
		OutImage.Data = FBase64::Encode(Encoded.GetData(), static_cast<uint32>(Encoded.Num()));
		OutImage.Label = FString::Printf(TEXT("t=%.3fs"), Time);
		return true;
	}

	/**
	 * Everything one video operation needs, copied out of the dispatching call so the worker reads
	 * no game-thread state for the whole of its run.
	 */
	struct FVideoWorkInput
	{
		FString Path;
		EVideoOperation Operation = EVideoOperation::Info;
		double Start = 0.0;
		double End = 0.0;
		int32 MaxFrames = 1;
		int32 MaxEdge = 512;
	};

	/** One video operation's finished output, handed to the game thread as a single message. */
	struct FVideoWorkOutput
	{
		FMediaVideoInfo Info;
		TArray<FToolsetImage> Images;
		FString Error;
	};

	/**
	 * The state one video operation's worker and the game thread share.
	 *
	 * Cancellation is polled by the worker rather than pushed to it, and the decoded output is
	 * handed over by the worker's last write: Output is complete before bWorkerFinished is stored,
	 * and the game thread reads it only once the worker has either signalled it or been joined.
	 *
	 * UAsyncFunctionResult runs its own claim over the same completion, so nothing here needs to
	 * arbitrate one.
	 */
	struct FVideoWorkerState
	{
		std::atomic<bool> bCancellationRequested{false};
		std::atomic<bool> bWorkerFinished{false};
		FVideoWorkOutput Output;
	};

	/**
	 * The admitted video operation, identified by the state its request and worker share.
	 *
	 * Weak, so a request destroyed without releasing admission cannot hold it for ever. Released
	 * ahead of the completion broadcast, so a caller starting another operation from inside that
	 * broadcast is not refused on behalf of work that has finished.
	 */
	static TWeakPtr<FVideoWorkerState, ESPMode::ThreadSafe> ActiveVideo;

	/**
	 * Releases admission if Worker still holds it.
	 *
	 * Conditional so that an unconditional reset here cannot clear admission a successor holds and
	 * hand a second concurrent operation to a third caller.
	 */
	static void ReleaseVideoAdmission(const TSharedRef<FVideoWorkerState, ESPMode::ThreadSafe>& Worker)
	{
		check(IsInGameThread());
		if (Worker == ActiveVideo)
		{
			ActiveVideo.Reset();
		}
	}

#if WITH_DEV_AUTOMATION_TESTS
	static TOptional<EVideoWorkerDispatch> VideoWorkerDispatchForTesting;
	void SetVideoWorkerDispatchForTesting(TOptional<EVideoWorkerDispatch> Dispatch)
	{
		check(IsInGameThread());
		VideoWorkerDispatchForTesting = Dispatch;
	}
#endif

	/**
	 * Where this request's work is to run.
	 *
	 * A platform without threads decodes on the calling thread, which blocks it for the length of
	 * the operation.
	 */
	static EVideoWorkerDispatch ChooseVideoWorkerDispatch()
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (VideoWorkerDispatchForTesting.IsSet())
		{
			return VideoWorkerDispatchForTesting.GetValue();
		}
#endif
		return FPlatformProcess::SupportsMultithreading() ? EVideoWorkerDispatch::Thread : EVideoWorkerDispatch::Inline;
	}

#if WITH_DEV_AUTOMATION_TESTS
	static TFunction<TUniquePtr<IVideoFrameReader>()> ReaderFactoryForTesting;
	void SetVideoReaderFactoryForTesting(TFunction<TUniquePtr<IVideoFrameReader>()> Factory)
	{
		// A test whose request never completes still runs its teardown. Aborting here would
		// take the process down and discard the report naming the test that hung, so the
		// swap is refused and surfaced instead.
		//
		// Admission is what guards the reader the factory builds. Thread liveness is a separate
		// question, and AreRequestsIdle() is where it is answered.
		if (!ensure(!ActiveVideo.IsValid()))
		{
			return;
		}
		ReaderFactoryForTesting = MoveTemp(Factory);
	}
#endif

	/**
	 * Runs one video operation to completion on the calling thread.
	 *
	 * The reader is a local, so the COM apartment and Media Foundation references Open takes are
	 * released before this returns, on the one thread that may release them. ShouldAbort is
	 * checked before each frame and handed to the reader, which polls it between decoded samples.
	 */
	static FVideoWorkOutput DecodeVideo(const FVideoWorkInput& Input, TFunctionRef<bool()> ShouldAbort)
	{
		FVideoWorkOutput Output;
		if (ShouldAbort())
		{
			Output.Error = VideoCanceledError;
			return Output;
		}

		TUniquePtr<IVideoFrameReader> Reader;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MediaToolset_OpenVideo);
#if WITH_DEV_AUTOMATION_TESTS
			Reader = ReaderFactoryForTesting ? ReaderFactoryForTesting() : IVideoFrameReader::Create();
#else
			Reader = IVideoFrameReader::Create();
#endif
			if (!Reader)
			{
				Output.Error = TEXT("Video decoding is not available on this platform.");
				return Output;
			}
			if (!Reader->Open(Input.Path, Output.Error))
			{
				if (Output.Error.IsEmpty())
				{
					Output.Error = TEXT("The video could not be opened.");
				}
				return Output;
			}
		}

		const FVideoFileInfo& Info = Reader->GetInfo();
		if (Input.Operation == EVideoOperation::Info)
		{
			Output.Info.DurationSeconds = Info.DurationSeconds;
			Output.Info.Width = Info.Dimensions.X;
			Output.Info.Height = Info.Dimensions.Y;
			Output.Info.FrameRate = Info.FrameRate;
			Output.Info.FrameCount = Info.FrameCount;
			Output.Info.bHasAudio = Info.bHasAudio;
			Output.Info.VideoCodec = Info.VideoCodec;
			return Output;
		}

		double Start = Input.Start;
		double End = Input.End;
		if (Input.Operation == EVideoOperation::Skim)
		{
			if (Info.DurationSeconds <= 0.0)
			{
				Output.Error = TEXT("The video reports a zero-length duration.");
				return Output;
			}
			Start = 0.0;
			End = Info.DurationSeconds;
		}
		TArray<double> Times;
		if (!MakeSampleTimes(Start, End, Info.DurationSeconds, Info.FrameRate, Input.MaxFrames, Times, Output.Error))
		{
			return Output;
		}

		TOptional<double> PreviousTime;
		for (const double Time : Times)
		{
			if (ShouldAbort())
			{
				Output.Error = VideoCanceledError;
				return Output;
			}
			TRACE_CPUPROFILER_EVENT_SCOPE(MediaToolset_DecodeFrame);
			FImage Frame;
			double ActualTime = 0.0;
			if (!Reader->ReadFrameAt(Time, Frame, ActualTime, ShouldAbort, Output.Error))
			{
				if (Output.Error.IsEmpty())
				{
					Output.Error = TEXT("The video frame could not be decoded.");
				}
				return Output;
			}
			if (!PreviousTime.IsSet() || ActualTime != PreviousTime.GetValue())
			{
				FToolsetImage Image;
				if (!EncodeFrame(Frame, Input.MaxEdge, ActualTime, Image, Output.Error))
				{
					return Output;
				}
				PreviousTime = ActualTime;
				Output.Images.Add(MoveTemp(Image));
			}
		}
		return Output;
	}

	static void RunVideoWorker(
		const FVideoWorkInput& Input,
		const TSharedRef<FVideoWorkerState, ESPMode::ThreadSafe>& Worker)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MediaToolset_VideoWorker);
		auto ShouldAbort = [&Worker]() { return Worker->bCancellationRequested.load(); };
		FVideoWorkOutput Output = DecodeVideo(Input, ShouldAbort);
		if (!Output.Error.IsEmpty())
		{
			// An abort is reported as one rather than as whichever step happened to notice it.
			Output.Images.Reset();
			if (ShouldAbort())
			{
				Output.Error = VideoCanceledError;
			}
		}
		Worker->Output = MoveTemp(Output);
		// Hand over and exit. Waiting for the game thread here would deadlock against a shutdown
		// drain that is itself waiting inside Join for this thread to exit.
		Worker->bWorkerFinished.store(true);
	}

	/**
	 * One video operation, decoded end to end off the dispatching call and, where the platform has
	 * threads, off the game thread entirely.
	 *
	 * The work is started from the first Tick() rather than from the dispatching call, so a request
	 * cancelled before then costs nothing at all. Tick() then waits for the worker to signal that
	 * it has finished, joins it and publishes what it produced; a shutdown that runs out of
	 * patience joins through Drain() instead.
	 */
	class FVideoRequest final : public FMediaRequest
	{
	public:
		FVideoRequest(
			const FString& InPath,
			EVideoOperation InOperation,
			double InStart,
			double InEnd,
			int32 InMaxFrames,
			int32 InMaxEdge,
			UAsyncFunctionResult* InResult)
			: Input{InPath, InOperation, InStart, InEnd, FMath::Clamp(InMaxFrames, 1, 30), FMath::Clamp(InMaxEdge, 64, 1568)}
			, Result(InResult)
			, Worker(MakeShared<FVideoWorkerState, ESPMode::ThreadSafe>())
		{
		}

		const TSharedRef<FVideoWorkerState, ESPMode::ThreadSafe>& GetWorkerState() const
		{
			return Worker;
		}

		virtual ~FVideoRequest() override
		{
			check(IsInGameThread());
			// Must leave no joinable thread behind, because FThread asserts when it is destroyed
			// while still joinable, and must not block on a decode nobody is waiting for.
			Worker->bCancellationRequested.store(true);
			JoinWorker();
		}

		virtual bool Tick() override
		{
			check(IsInGameThread());
			if (bRetired)
			{
				return false;
			}
			if (CanTouchResultObject() && Result->IsCanceled())
			{
				Cancel();
			}
			if (!bWorkerStarted)
			{
				if (Worker->bCancellationRequested.load())
				{
					PublishOutcome();
					return false;
				}
				bWorkerStarted = true;
				const EVideoWorkerDispatch Dispatch = ChooseVideoWorkerDispatch();
				if (Dispatch == EVideoWorkerDispatch::Thread)
				{
					NoteWorkerThreadStarted();
					bWorkerThreadUnjoined = true;
					Thread = FThread(TEXT("MediaToolsetVideo"),
						[WorkerInput = Input, WorkerState = Worker]()
						{
							RunVideoWorker(WorkerInput, WorkerState);
						});
					return true;
				}
				if (Dispatch == EVideoWorkerDispatch::Inline)
				{
					RunVideoWorker(Input, Worker);
				}
				PublishOutcome();
				return false;
			}
			if (!Worker->bWorkerFinished.load())
			{
				return true;
			}
			JoinWorker();
			PublishOutcome();
			return false;
		}

		virtual void Cancel() override
		{
			Worker->bCancellationRequested.store(true);
		}

		virtual void Drain() override
		{
			check(IsInGameThread());
			if (bRetired)
			{
				return;
			}
			Cancel();
			// Worker code lives in this DLL and has to be gone before it unloads, so this blocks.
			//
			// The wait is for the operation under way to notice the cancellation, not for the
			// request to finish: one seek plus one sample inside the sample loop, where the
			// predicate reaches ReadFrameAt. A cancellation during Open waits for all of Open,
			// which takes no predicate and is therefore uninterruptible through module loads,
			// MFStartup (about 345 ms on a session's first call) and the edit-list box walk,
			// unbounded on a network path.
			//
			// The worker takes the loader lock inside Open while the game thread can be blocked
			// here. Safe because FModuleManager runs ShutdownModule(), this method's caller,
			// before it reaches FreeDllHandle, and because this module returns false from
			// SupportsDynamicReloading() -- flipping that is what would deadlock.
			JoinWorker();
			PublishOutcome();
		}

	private:
		/**
		 * Settles this request's result with whatever its worker produced.
		 *
		 * Everything this request owns is given up before the result is published, and nothing is
		 * touched after: SetError and SetValue broadcast OnCompleted synchronously here, and a
		 * listener may re-enter this module from inside that broadcast, up to and including
		 * shutting it down.
		 */
		void PublishOutcome()
		{
			check(IsInGameThread());
			bRetired = true;
			ReleaseVideoAdmission(Worker);
			if (!CanTouchResultObject())
			{
				return;
			}
			if (!bWorkerStarted)
			{
				Result->SetError(VideoCanceledError);
				return;
			}
			if (!Worker->bWorkerFinished.load())
			{
				// Work that began and did not reach the end of its run has no output to publish,
				// and the empty one it left behind would otherwise read as a successful decode of
				// nothing. Logged because the caller cannot tell this from a decode that failed.
				UE_LOGF(LogMediaToolset, Warning, "A video operation's work never ran to completion; reporting it as an error rather than as an empty result.");
				Result->SetError(VideoUnfinishedError);
				return;
			}
			FVideoWorkOutput& Output = Worker->Output;
			if (!Output.Error.IsEmpty())
			{
				Result->SetError(Output.Error);
			}
			else if (Input.Operation == EVideoOperation::Info)
			{
				CastChecked<UToolCallAsyncResultMediaVideoInfo>(Result.Get())->SetValue(MoveTemp(Output.Info));
			}
			else
			{
				CastChecked<UToolCallAsyncResultImageArray>(Result.Get())->SetValue(MoveTemp(Output.Images));
			}
		}

		void JoinWorker()
		{
			if (!bWorkerThreadUnjoined)
			{
				return;
			}
			bWorkerThreadUnjoined = false;
			Thread.Join();
			NoteWorkerThreadJoined();
		}

		FVideoWorkInput Input;
		TStrongObjectPtr<UAsyncFunctionResult> Result;
		TSharedRef<FVideoWorkerState, ESPMode::ThreadSafe> Worker;
		FThread Thread;
		bool bWorkerStarted = false;
		bool bWorkerThreadUnjoined = false;
		bool bRetired = false;
	};

	void StartVideoRequest(
		const FString& FullPath,
		EVideoOperation Operation,
		double Start,
		double End,
		int32 MaxFrames,
		int32 MaxEdge,
		UAsyncFunctionResult* Result)
	{
		if (ActiveVideo.IsValid())
		{
			Result->SetError(TEXT("A video operation is already running in the background. Retry after it completes."));
			return;
		}
		if (Operation == EVideoOperation::Sample && (!FMath::IsFinite(Start) || !FMath::IsFinite(End)))
		{
			Result->SetError(TEXT("StartSeconds and EndSeconds must be finite."));
			return;
		}
		if (Operation != EVideoOperation::Info)
		{
			// Brought up here rather than on the worker: starting a module is game-thread work,
			// and by the time the worker encodes a frame it only needs the pointer.
			FModuleManager::LoadModulePtr<IImageWrapperModule>("ImageWrapper");
		}
		TSharedRef<FVideoRequest> Request = MakeShared<FVideoRequest>(FullPath, Operation, Start, End, MaxFrames, MaxEdge, Result);
		ActiveVideo = Request->GetWorkerState();
		AddRequest(Request);
	}
}
