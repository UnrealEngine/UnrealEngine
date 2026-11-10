// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE
{
	namespace AndroidVulkan
	{
		// The system loader remains selected until a candidate probe succeeds.

		// Returns the candidate path, or null.
		const ANSICHAR* GetLoaderLibraryCandidate();
		// Returns the candidate handle, or null.
		void* GetLoaderLibraryCandidateHandle();
		// Selects and retains the candidate.
		void CommitLoaderLibraryCandidate();
		// Closes and clears the candidate.
		void RejectLoaderLibraryCandidate();
		// Prevents further candidate registration.
		void LockLoaderLibrary();
	}
}
