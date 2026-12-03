// Copyright Epic Games, Inc. All Rights Reserved.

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
