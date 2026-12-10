// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if !UE_BUILD_SHIPPING

#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "VersePredictsContext.h"
#include "VersePredictsTypes.h"

class APlayerController;
class UWorld;

#define UE_API VERSEPREDICTS_API

/**
 * Replication events an automated test can observe.
 */
namespace VersePredictsTest
{
	struct FPayloadApplied
	{
		/**
		 * Objects that took a field write.
		 * Empty for a payload carrying nothing but function cells.
		 * Valid only for the duration of the broadcast.
		 */
		TArrayView<const FVersePredictsID> AppliedObjects;

		int32 PayloadIndex = 0;

		/** The client world that applied the payload. Several clients can share a process, and every listener hears every client's applies. */
		const UWorld* World = nullptr;

		/** The client node that applied the payload, for calls that take one, such as ClientNumPredictsFuncsInContext. */
		FVersePredictsNode Node;
	};

	/** Fires on a client at the end of every replication apply, whether or not a field was written. */
	using FClientOnPayloadApplied = TMulticastDelegate<void(const FPayloadApplied&)>;
	UE_API extern FClientOnPayloadApplied ClientOnPayloadApplied;

	/** Fires on the server for each payload with a main chunk built for a client, before it goes out. */
	using FServerOnPayloadBuilt = TMulticastDelegate<void(APlayerController* /*Client*/, int32 /*PayloadIndex*/)>;
	UE_API extern FServerOnPayloadBuilt ServerOnPayloadBuilt;
}

#undef UE_API

#endif // !UE_BUILD_SHIPPING
