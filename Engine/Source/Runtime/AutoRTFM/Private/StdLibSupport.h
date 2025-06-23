// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

namespace AutoRTFM
{

// A temporary fallback path for looking up standard library closed variants
// functions from their open function address. If the closed function is found
// then the function ensures as this should have been caught by a declaration
// in an AutoRTFM External Mapping file. 
// Do not add new entries to this function as it will be removed once we're
// confident that the AEM files entirely cover these mappings.
void* LookupStdLibFunctionAndEnsureIfFound(void* Open);

}  // AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
