// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "HAL/Thread.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "WindowShare/UnrealCanvasWindowShareProtocol.h"

#include <atomic>

class FSocket;
class FTcpListener;
struct FIPv4Endpoint;

/** One composited picture of a shared window, RGBA, tightly packed. Immutable once published. */
struct FUnrealCanvasWindowFrame
{
	uint32 ShareId = 0;
	int32 Width = 0;
	int32 Height = 0;
	TArray<uint8> Rgba;
	/** The last input the game thread applied before the frame was drawn, and when. */
	uint32 AppliedSeq = 0;
	double AppliedTime = 0.0;
	/** When the render thread queued the copy of the window's back buffer. */
	double CopyTime = 0.0;
	/** When the composite was done. */
	double PublishTime = 0.0;
	/** Windows composited: the host and the popups over it. */
	uint8 Layers = 0;
	UE::UnrealCanvasBridge::WindowShare::ECursorShape Cursor = UE::UnrealCanvasBridge::WindowShare::ECursorShape::Default;
	bool bClosed = false;
	UE::UnrealCanvasBridge::WindowShare::EClosedReason ClosedReason = UE::UnrealCanvasBridge::WindowShare::EClosedReason::NotShared;
	uint64 Hash = 0;
};

/**
 * Serves shared windows' frames over TCP and reads the clients' input (wire format in UnrealCanvasWindowShareProtocol.h).
 * A worker thread services the clients; frames are published from any thread, input is drained on the game thread.
 * The socket helpers mirror FUnrealCanvasViewportStreamer's.
 */
class FUnrealCanvasWindowStreamer
{
public:
	FUnrealCanvasWindowStreamer();
	~FUnrealCanvasWindowStreamer();

	/** Listens on Port (0 for any free one). Game thread. */
	bool Start(int32 Port, FString& OutError);

	/** Disconnects every client and joins the worker. Game thread. */
	void Stop();

	bool IsRunning() const
	{
		return bRunning;
	}

	int32 GetPort() const
	{
		return Port;
	}

	/** A share that has no frame yet: a client that selects it waits for its first frame instead of being told it is
	 *  not shared. Any thread. */
	void OpenShare(uint32 ShareId);

	/** Makes Frame the latest of its share, unless it shows the same pixels and cursor as the one before or the share
	 *  has closed. Any thread. */
	void Publish(const TSharedRef<FUnrealCanvasWindowFrame, ESPMode::ThreadSafe>& Frame);

	/** Publishes the share's last frame again flagged closed, so a waiting client learns the window went away and why.
	 *  Nothing the share publishes later replaces it. */
	void MarkClosed(uint32 ShareId, UE::UnrealCanvasBridge::WindowShare::EClosedReason Reason);

	/** Services the clients on the calling thread until every client waiting on a closed share has been sent its closed
	 *  frame, or TimeoutSeconds pass. For quitting, before Stop. Game thread. */
	void FlushClosedFrames(double TimeoutSeconds);

	/** The share's latest frame and its frame id, or null. Any thread. */
	TSharedPtr<FUnrealCanvasWindowFrame, ESPMode::ThreadSafe> GetLatestFrame(uint32 ShareId, uint32& OutFrameId) const;

	/** Moves the input read since the last call into OutInputs, resolved to a share. Game thread. */
	void DrainInput(TArray<UE::UnrealCanvasBridge::WindowShare::FWindowInput>& OutInputs);

	/** Whether a connected client is watching ShareId. */
	bool IsShareWanted(uint32 ShareId) const;

	/** The share a client that selected none sees: the newest. */
	void SetDefaultShare(uint32 ShareId)
	{
		DefaultShare.store(ShareId, std::memory_order_relaxed);
	}

	int32 GetClientCount() const
	{
		return ClientCount.load(std::memory_order_relaxed);
	}

private:
	struct FClient
	{
		FSocket* Socket = nullptr;
		UE::UnrealCanvasBridge::WindowShare::FClientChannel Channel;
		uint32 LastSentShare = 0;
		uint32 LastSentFrameId = 0;
		bool bHasSentFrame = false;
	};

	struct FPublished
	{
		TSharedPtr<FUnrealCanvasWindowFrame, ESPMode::ThreadSafe> Frame;
		uint32 FrameId = 0;
	};

	bool OnClientConnected(FSocket* ClientSocket, const FIPv4Endpoint& Endpoint);
	void WorkerLoop();
	/** Reads the clients and answers their waiting requests. Returns how many clients have not been sent their share's
	 *  closed frame yet because they have not asked since it closed. */
	int32 ServiceClients();
	uint32 ResolveShare(uint32 Selected) const;
	/** Under FramesMutex: shrinks closed frames kept longer than a client needs to read them to 1x1. */
	void ShrinkOldClosedFrames(double Now);

	TUniquePtr<FTcpListener> Listener;
	FSocket* ListenSocket = nullptr;
	int32 Port = 0;
	bool bRunning = false;

	std::atomic<bool> bWorkerRun{false};
	FThread Worker;

	FCriticalSection ClientsMutex;
	TArray<FClient> Clients;
	std::atomic<int32> ClientCount{0};

	mutable FCriticalSection FramesMutex;
	TMap<uint32, FPublished> Frames;
	/** Shares open and not yet closed; a selected id in neither this nor Frames is not shared. Under FramesMutex. */
	TSet<uint32> OpenShares;

	FCriticalSection InputMutex;
	TArray<UE::UnrealCanvasBridge::WindowShare::FWindowInput> PendingInput;

	mutable FCriticalSection WantedMutex;
	TSet<uint32> WantedShares;

	std::atomic<uint32> DefaultShare{0};
};
