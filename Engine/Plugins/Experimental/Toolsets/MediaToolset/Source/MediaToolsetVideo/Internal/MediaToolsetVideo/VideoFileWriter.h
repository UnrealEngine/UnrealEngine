// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Templates/UniquePtr.h"

namespace UE::MediaToolsetVideo
{
	/** Encodes timestamped BGRA8 frames to an H.264 MP4. Created, used and destroyed on one thread. */
	class IVideoFileWriter
	{
	public:
		/** Destroying a writer before Finalize succeeds deletes its .partial file; nothing exists at the final path. */
		virtual ~IVideoFileWriter() = default;

		/**
		 * Creates FilesystemPath + ".partial", failing rather than replacing one that already exists. Dimensions are
		 * rounded down to even and must then be at least 2x2. FrameRate is nominal; per-frame timestamps are authoritative.
		 */
		virtual bool Open(const FString& FilesystemPath, FIntPoint Dimensions, double FrameRate, FString& OutError) = 0;

		/** The dimensions Open settled on, after rounding. */
		virtual FIntPoint GetDimensions() const = 0;

		/** Appends one top-down BGRA8 frame of GetDimensions() pixels. TimeSeconds must strictly increase from zero. */
		virtual bool WriteFrame(TConstArrayView<FColor> Pixels, double TimeSeconds, FString& OutError) = 0;

		/** Flushes, closes, and renames the .partial file to FilesystemPath, failing rather than replacing a file there. */
		virtual bool Finalize(FString& OutError) = 0;

		/** A writer for this platform, or nullptr where none exists. */
		[[nodiscard]] MEDIATOOLSETVIDEO_API static TUniquePtr<IVideoFileWriter> Create();

		/**
		 * Whether Create's writer can work here, checked without starting one. On failure OutError names the
		 * platform that has no writer, or the Media Foundation DLL that is missing.
		 */
		[[nodiscard]] MEDIATOOLSETVIDEO_API static bool IsSupported(FString& OutError);
	};
}
