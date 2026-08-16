// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Viz/VizEvents.h"
#include "JOULECore/Public/Viz/JouleVizCapture.h"

#include "HAL/PlatformTime.h"

#include <atomic>
#include <cstdio>
#include <string>

namespace JOULE
{
	class FJouleVizCaptureSink : public FVizSink
	{
	public:
		FJouleVizCaptureSink() : Capture(MakeShared<FJouleVizCapture>()) {}

		void Emit(std::string JsonEvent) override
		{
			if (!JsonEvent.empty() && JsonEvent[0] == '{')
			{
				char Stamp[32];
				std::snprintf(Stamp, sizeof(Stamp), "{\"ts\":%.3f,", FPlatformTime::Seconds() - StartSeconds);
				JsonEvent.replace(0, 1, Stamp);
			}

			FScopeLock Lock(&Capture->LogCs);
			Capture->Log.push_back(MoveTemp(JsonEvent));
		}

		int NextTopoId() override
		{
			return TopoCounter.fetch_add(1);
		}

		int NewTopo(const MatX& Rest, const MatXi& F) override
		{
			const int Id = NextTopoId();
			Emit(Events::Topology(Id, Rest, F));
			return Id;
		}

		void PutBlob(const std::string& Key, std::string Json) override
		{
			FScopeLock Lock(&Capture->BlobCs);
			Capture->Blobs[Key] = MoveTemp(Json);
		}

		int NextBinId() override
		{
			return BinCounter.fetch_add(1);
		}

		void PutBin(int Id, std::string Bytes) override
		{
			FScopeLock Lock(&Capture->BinCs);
			Capture->Bins[Id] = MoveTemp(Bytes);
		}
		
		/** The recording being filled; handed to the history when the solve ends */
		TSharedRef<FJouleVizCapture> Capture;

		/** Capture epoch: every event's "ts" is seconds since this sink was created */
		const double StartSeconds = FPlatformTime::Seconds();
		
	private:
		std::atomic<int> TopoCounter{0};
		std::atomic<int> BinCounter{0};
	};
}
