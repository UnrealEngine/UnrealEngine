// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Signing/ScopedSigningC2PA.h"

#include "Misc/AssertionMacros.h"

namespace UE::ProvenanceC2PA
{
FScopedSigningC2PA::FScopedSigningC2PA(std::atomic<bool>& InOutIsSigning)
	: bIsSigning(InOutIsSigning)
	, bIsExclusive(ensureMsgf(!InOutIsSigning.exchange(true), TEXT("A signing call started while another one ran on the same data. It fails.")))
{
}

FScopedSigningC2PA::~FScopedSigningC2PA()
{
	if (bIsExclusive)
	{
		bIsSigning = false;
	}
}
}
