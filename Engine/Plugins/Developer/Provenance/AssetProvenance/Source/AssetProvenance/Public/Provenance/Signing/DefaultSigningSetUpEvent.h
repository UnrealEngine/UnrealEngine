// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Provenance/Signing/ESetUpDefaultSigningResult.h"
#include "UObject/NameTypes.h"

namespace UE::AssetProvenance
{
/** AssetProvenance tried to set up default signing for a standard. */
struct FDefaultSigningSetUpEvent
{
	/** The identifier the standard was registered with. */
	FName StandardIdentifier;

	/** Success or Failed. */
	ESetUpDefaultSigningResult Result = ESetUpDefaultSigningResult::Failed;
};

/** @see ISigningSetupWorkflow::OnDefaultSigningSetUp */
using FOnDefaultSigningSetUp = TMulticastDelegate<void(const FDefaultSigningSetUpEvent&)>;
}
