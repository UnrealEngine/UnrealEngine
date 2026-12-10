// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"

struct FNetworkPhysicsData;

namespace UE::NetworkPhysics
{
	/** The full serialization of one object */
	struct FSnapshotBits
	{
		TArray<uint8> Bytes;
		int64 NumBits = 0;
	};

	/**
	 * The full serialization of each object that one snapshot record holds, keyed by the object's address. The record keeps
	 * the objects alive and does not change them, so each object is serialized once for all connections.
	 */
	using FSnapshotBitCache = TMap<const void*, FSnapshotBits>;

	/**
	 * Active while the network physics snapshot serializes one object. Legacy NetSerialize then writes the layouts inline
	 * instead of as NetTokens, so the stream needs no package map.
	 */
	struct FSnapshotCodecContext
	{
		bool bActive = false;
		/** Quantization type of the object, because the reader cannot resolve the object's component in time */
		uint8 QuantizationType = 0;
		/** Server only: the caches of the record that is written and of its base record. Null when there is no cache. */
		FSnapshotBitCache* RecordBitCache = nullptr;
		FSnapshotBitCache* BaseBitCache = nullptr;
		/**
		 * Input relay: an input of the object's type whose layout both ends assume, so the data can leave the layout out.
		 * The writer and the reader each use their own template, and the relay drops a record whose layout hashes differ.
		 */
		const FNetworkPhysicsData* RelayLayout = nullptr;
		/** Input relay: the first frame of each record is an offset from this frame */
		int32 RelayBaseFrame = 0;
	};

	ENGINE_API FSnapshotCodecContext& GetSnapshotCodecContext();

	struct FScopedSnapshotCodec
	{
		explicit FScopedSnapshotCodec(const uint8 InQuantizationType, FSnapshotBitCache* InRecordBitCache = nullptr, FSnapshotBitCache* InBaseBitCache = nullptr)
			: Context(GetSnapshotCodecContext())
			, Previous(Context)
		{
			Context.bActive = true;
			Context.QuantizationType = InQuantizationType;
			Context.RecordBitCache = InRecordBitCache;
			// The two caches must differ, because an add to one map can move the entries that the other lookup returned
			Context.BaseBitCache = InBaseBitCache != InRecordBitCache ? InBaseBitCache : nullptr;
			Context.RelayLayout = nullptr;
			Context.RelayBaseFrame = 0;
		}
		~FScopedSnapshotCodec()
		{
			Context = Previous;
		}

		UE_NONCOPYABLE(FScopedSnapshotCodec);

	private:
		FSnapshotCodecContext& Context;
		FSnapshotCodecContext Previous;
	};
}
