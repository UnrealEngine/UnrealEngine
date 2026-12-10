// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Engine/NetConnection.h"
#include "ReplayTypes.h"
#include "DemoNetConnection.generated.h"

class APlayerController;
class FObjectReplicator;
class UDemoNetDriver;

/**
 * Simulated network connection for recording and playing back game sessions.
 */
UCLASS(transient, config=Engine, MinimalAPI)
class UDemoNetConnection : public UNetConnection
{
	GENERATED_BODY()

public:
	ENGINE_API UDemoNetConnection(const FObjectInitializer& ObjectInitializer);

	// UNetConnection interface.

	ENGINE_API virtual void InitConnection( class UNetDriver* InDriver, EConnectionState InState, const FURL& InURL, int32 InConnectionSpeed = 0, int32 InMaxPacket=0) override;
	ENGINE_API virtual FString LowLevelGetRemoteAddress( bool bAppendPort = false ) override;
	ENGINE_API virtual FString LowLevelDescribe() override;
	ENGINE_API virtual void LowLevelSend(void* Data, int32 CountBits, FOutPacketTraits& Traits) override;

	UE_DEPRECATED_OVERRIDE(5.6, "Replaced with a version that doesn't have a saturate option.")
	ENGINE_API virtual int32 IsNetReady( bool Saturate ) override;
	
	virtual bool IsNetReady() const override
	{
		return true;
	}

	ENGINE_API virtual void Tick(float DeltaSeconds) override;
	ENGINE_API virtual void FlushNet( bool bIgnoreSimulation = false ) override;
	ENGINE_API virtual void HandleClientPlayer( APlayerController* PC, class UNetConnection* NetConnection ) override;
	ENGINE_API virtual TSharedPtr<const FInternetAddr> GetRemoteAddr() override;
	ENGINE_API virtual bool ClientHasInitializedLevel( const ULevel* TestLevel ) const override;
	ENGINE_API virtual TSharedPtr<FObjectReplicator> CreateReplicatorForNewActorChannel(UObject* Object) override;
	virtual FString RemoteAddressToString() const override { return TEXT("Demo"); }

	ENGINE_API virtual void NotifyActorNetGUID(UActorChannel* Channel) override;
	ENGINE_API virtual void NotifyActorChannelCleanedUp(UActorChannel* Channel, EChannelCloseReason CloseReason) override;

	/**
	 * Rewrites Bunch.ChIndex from the recorded index to the local one, peeking the rest of the bunch header for open bunches.
	 * Sets bOutDropBunch for bunches addressed to a recorded actor channel that has no live local channel.
	 * @return False if no local channel index is free.
	 */
	ENGINE_API virtual bool RemapRecordedChannelIndex(FBitReader& Reader, FInBunch& Bunch, bool bHasPartialCustomExportsFinalBit, bool& bOutDropBunch) override;
	ENGINE_API virtual void NotifyRecordedChannelClosed(int32 RecordedChIndex, int32 LocalChIndex) override;
	ENGINE_API virtual void NotifyRecordedChannelCreated(int32 RecordedChIndex, int32 LocalChIndex, UChannel& Channel) override;
	ENGINE_API virtual void CloseSupersededActorChannel(UActorChannel& Channel) override;

	/**
	 * Brackets a level fast forward while channel indices are remapped. Call Begin first and End once the fast forward finishes.
	 * @param bCaughtUpToLiveStream False if the fast forward stopped reading before the live stream position.
	 */
	ENGINE_API void BeginFastForwardChannelRemap();
	ENGINE_API void EndFastForwardChannelRemap(bool bCaughtUpToLiveStream);

	/** Sets the recorded time of the packet that is about to be processed. Channels opened by it are stamped with this time. */
	void SetPlaybackPacketTime(float TimeSeconds) { PlaybackPacketTimeSeconds = TimeSeconds; }

	virtual void InitRemoteConnection(UNetDriver* InDriver, class FSocket* InSocket, const FURL& InURL, const class FInternetAddr& InRemoteAddr, EConnectionState InState, int32 InMaxPacket = 0, int32 InPacketOverhead = 0) override {}
	virtual void InitLocalConnection(UNetDriver* InDriver, class FSocket* InSocket, const FURL& InURL, EConnectionState InState, int32 InMaxPacket = 0, int32 InPacketOverhead = 0) override {}

public:

	ENGINE_API virtual void Serialize(FArchive& Ar) override;

	/** @return The DemoRecording driver object */
	inline class UDemoNetDriver* GetDriver()
	{
		return (UDemoNetDriver*)Driver;
	}

	/** @return The DemoRecording driver object */
	inline const class UDemoNetDriver* GetDriver() const
	{
		return (UDemoNetDriver*)Driver;
	}

	TMap<FNetworkGUID, UActorChannel*>& GetOpenChannelMap() { return OpenChannelMap; }

protected:
	ENGINE_API virtual void DestroyIgnoredActor(AActor* Actor) override;

	ENGINE_API void QueueNetStartupActorForRewind(AActor* Actor);

private:
	ENGINE_API void TrackSendForProfiler(const void* Data, int32 NumBytes);

	struct FRemappedChannelIndex
	{
		int32 LocalIndex = INDEX_NONE;

		/** Unset until the channel has been created for the open bunch. */
		TWeakObjectPtr<UChannel> Channel;

		/** Recorded time of the packet that opened the channel, used to tell which of two entries for the same recorded index is newer. */
		float OpenTimeSeconds = 0.0f;
	};

	/** Recorded to local channel index entries, plus a lookup from the local index so an entry can also be removed by its local index. */
	struct FRemappedChannelIndexTable
	{
		FRemappedChannelIndex* Find(int32 RecordedIndex) { return Entries.Find(RecordedIndex); }
		const FRemappedChannelIndex* Find(int32 RecordedIndex) const { return Entries.Find(RecordedIndex); }

		/** Adds an entry, replacing any entry that uses the same recorded or local index. */
		FRemappedChannelIndex& Add(int32 RecordedIndex, int32 LocalIndex);

		bool Remove(int32 RecordedIndex);
		void RemoveByLocalIndex(int32 LocalIndex);
		void Reset();

		TMap<int32, FRemappedChannelIndex> Entries;

	private:
		/** The recorded index of the entry that uses each local index, INDEX_NONE if none. */
		TArray<int32> RecordedIndexByLocalIndex;
	};

	/** The table that bunches are currently routed through, the fast forward table while a level fast forward is running. */
	FRemappedChannelIndexTable& GetActiveRemappedChannelIndices();

	/** True if the entry still refers to the channel that sits at its local index. */
	bool IsRemappedChannelLive(const FRemappedChannelIndex& Entry) const;

	/** Closes the channel for Entry when its recorded index (RecordedIndex, used for logging) has been handed to a newer channel. */
	void CloseStaleRemappedChannel(const FRemappedChannelIndex& Entry, int32 RecordedIndex);

	/** Returns a free local index that no static channel uses, or INDEX_NONE. The search continues after the index handed out last time. */
	int32 GetFreeRemappedChannelIndex();

	/** Removes entries in both remap tables that point at LocalIndex, which is about to be handed out again. */
	void RemoveRemappedChannelIndicesUsing(int32 LocalIndex);

	/** Closes the channels that were superseded while the channels were ticking. */
	void CloseSupersededChannels();

	TMap<FNetworkGUID, UActorChannel*> OpenChannelMap;

	/** Maps each recorded actor channel index to its local channel index. Only used while channel indices are remapped. */
	FRemappedChannelIndexTable RemappedChannelIndices;

	/** Same as RemappedChannelIndices, but for the channels opened by the level fast forward that is running. */
	FRemappedChannelIndexTable FastForwardRemappedChannelIndices;

	/** Indices reserved by channel definitions with a static index. They are never remapped or handed out to actor channels. */
	TArray<int32> StaticChannelIndices;

	/** Closing a channel while the channels tick would shift the list that is being ticked, so a superseded channel is closed after the tick instead. */
	TArray<TWeakObjectPtr<UActorChannel>> SupersededChannels;

	int32 NextFreeRemappedChannelIndex = 1;

	bool bTickingChannels = false;

	float PlaybackPacketTimeSeconds = 0.0f;

	bool bFastForwardingRemappedChannels = false;
};
