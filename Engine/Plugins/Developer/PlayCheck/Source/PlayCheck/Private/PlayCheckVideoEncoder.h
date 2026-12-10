// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"
#include "RHIFwd.h"

// How an FPlayCheckVideoEncoder is opened, as USimpleVideoEncoder's minimal config. Width and Height must be even
// (H.264 4:2:0).
struct FPlayCheckVideoEncoderConfig
{
	int32 Width = 0;
	int32 Height = 0;
	int32 Fps = 30;
	int32 TargetBitrate = 12000000;
	int32 MaxBitrate = 18000000;
	// Debug, ignored in shipping builds: every this many frames, the worker counts the frame's copy as timed out once its
	// wait ends, and encodes it as it does any. 0 takes capture.RealtimeDebugForceCopyTimeoutEvery, read when Open runs.
	int32 DebugForceCopyTimeoutEvery = 0;
};

// Sleeps for capture.GpuRecorderDebugEncodeDelayMs; an encoder's worker calls it before each frame. Not in shipping builds.
void SleepPlayCheckDebugEncodeDelay();

// One encoded H.264 access unit, Annex-B, as the encoder returned it.
struct FPlayCheckVideoPacket
{
	TArray<uint8> Data;
	// The millisecond timestamp its frame was sent with.
	uint32 TimestampMs = 0;
	bool bKeyframe = false;
};

// FPlayCheckVideoEncoder: the Realtime recorder's hardware H.264 encoder. It is AVCodecs' FVideoEncoder over
// FVideoResourceRHI on FAVDevice::GetHardwareDevice() -- whichever hardware backend AVCodecs registered (NVENC through
// the NVCodecs plugin) -- and never calls a vendor API itself. Packets are muxed by FPlayCheckMp4Muxer.
//
// It is always asynchronous, on USimpleVideoEncoder's model: each frame is copied into a pooled encoder texture on the
// render thread, a GPU fence is written after the copy, and a worker thread waits for the fence before encoding,
// because AVCodecs hands the texture to the encoder with a fence it never signals and the encoder reads it on its own
// queue. A copy not seen complete within the wait is encoded anyway, as USimpleVideoEncoder does, and counted
// (GetCopyTimeoutCount) and warned about. Unlike USimpleVideoEncoder it bounds the frames in flight (MaxFramesInFlight):
// SendFrame drops a frame when that many are waiting. Open warms the encoder up with one throwaway frame, whose packets
// are discarded, because AVCodecs creates the session at the first frame and that took about 250 ms; a warm-up frame
// whose upload is not seen complete within the wait is not encoded, and the session is created at the first frame.
// Every AVCodecs result is handled here: a refusal, Fatal or not, is a warning and a count, never a crash.
//
// Not internally synchronized beyond the worker: Open, SendFrame, Flush and Close come from one owner. ReceivePackets
// may be called from any thread.
class FPlayCheckVideoEncoder
{
public:
	// Frames copied and not yet encoded, at most, per encoder -- so per filmed client, each of which has its own -- counting
	// the warm-up frame until the worker has encoded it. When that many are waiting for the worker, SendFrame drops the next.
	static constexpr int32 MaxFramesInFlight = 6;

	FPlayCheckVideoEncoder();
	~FPlayCheckVideoEncoder();

	FPlayCheckVideoEncoder(const FPlayCheckVideoEncoder&) = delete;
	FPlayCheckVideoEncoder& operator=(const FPlayCheckVideoEncoder&) = delete;

	// Creates the AVCodecs encoder and starts its worker. False, with GetLastError set, when no hardware H.264 encoder
	// takes this device and config (HasNoHardwareBackend), one does and refuses to open (an exhausted session limit, a
	// driver error), or the worker cannot start. The render or game thread. An encoder that closed itself is closed here before it reopens.
	// Then queues a throwaway frame at the opened size (on the render thread, without waiting) for the worker to encode
	// first, so the session exists before the first real frame, which is forced to a keyframe; a refusal of it is logged.
	bool Open(const FPlayCheckVideoEncoderConfig& InConfig);
	bool IsOpen() const;

	// Render thread: copies Source (the opened size, PF_B8G8R8A8) into a pooled texture and queues it. True when
	// queued; if the encoder then refuses it, no packet carries its timestamp. False, the frame dropped, when the
	// encoder is not open, MaxFramesInFlight frames are already waiting, or no texture could be created.
	// TimeoutSeconds > 0 is for a caller that must not lose the frame to a busy encoder: with MaxFramesInFlight frames
	// waiting it blocks until the worker finishes the oldest, at most that long; OutWaitedSeconds is the time blocked, 0
	// when a texture was free. Once a wait has run out, later calls do not wait until a frame finishes, so an encoder that
	// stopped costs one wait and not one per frame.
	bool SendFrame(const FTextureRHIRef& Source, double TimestampSeconds, bool bForceKeyframe, double TimeoutSeconds = 0.0, double* OutWaitedSeconds = nullptr);

	// Every packet produced so far, in encode order. Any thread.
	void ReceivePackets(TArray<FPlayCheckVideoPacket>& OutPackets);

	// Frames encoded though their copy was not seen complete within the worker's wait, since Open. Final once Flush has
	// returned; 0 after Close.
	int32 GetCopyTimeoutCount() const;

	// Encodes every queued frame and stops the worker, leaving the encoder open so ReceivePackets collects the tail. On
	// the game thread it flushes rendering commands first, so a frame queued by a render command is not missed; on the
	// render thread every frame is already queued; elsewhere the caller must have waited for them.
	void Flush();

	// Drops frames still queued and releases the encoder, logging how long the frames' copies took to land and how many
	// frames were refused, dropped or encoded before their copy was seen complete. Safe to call more than once.
	void Close();

	const FString& GetLastError() const { return LastError; }
	// Whether the last Open failed because no hardware H.264 encoder takes this device and config (HasHardwareBackend),
	// rather than one that refused to open (an exhausted session limit) or a worker that would not start.
	bool HasNoHardwareBackend() const { return bNoHardwareBackend; }

	// Whether a platform H.264 encoder (NVENC, AMF) takes the hardware device and InConfig under InterfaceType. AVCodecs'
	// RHI wrapper is registered for every RHI, so only the encoders of the platform resource it wraps tell.
	static bool HasHardwareBackend(ERHIInterfaceType InterfaceType, const FPlayCheckVideoEncoderConfig& InConfig);

private:
	FString LastError;
	bool bNoHardwareBackend = false;

	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
