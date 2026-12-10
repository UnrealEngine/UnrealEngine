// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class FInternetAddr;

namespace UE::Net::AddressSelection
{
	enum class EAddressFamily : uint8
	{
		IPv4,
		IPv6,
	};

	// How much the table knew of a race's candidates when it started; a label for the counters, the analytics and the log.
	enum class ERaceMode : uint8
	{
		Handshake,	// some address unknown to the table
		Table,		// every address known to the table, measured or demoted
	};

	/** What one connection's race decided */
	struct FAddressSelectionResult
	{
		// True once the race has finished, a one-candidate race included; the other fields are meaningful from then on.
		bool bRaced = false;
		ERaceMode Mode = ERaceMode::Handshake;
		// Unset when every candidate failed.
		TOptional<EAddressFamily> WinnerFamily;
		// The table's preferred family at the race's start, when it applied: both families offered and no candidate measured. BuildSendOrder
		// leads with it unless its candidates are demoted.
		TOptional<EAddressFamily> FamilyHint;

		// Quantized by the server tick; for logs and counters.
		TOptional<double> WinnerHandshakeRttSeconds;
		// Best answer from the other family, if it answered in time to be measured.
		TOptional<double> LosingFamilyHandshakeRttSeconds;

		int32 HardFailures = 0;

		// First candidate of each family in attempt order; unset when the family was not offered.
		TSharedPtr<FInternetAddr> IPv6Address;
		TSharedPtr<FInternetAddr> IPv4Address;
	};
}
