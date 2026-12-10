// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Read contract v1 of the config service, written by hand from the service specification. Replace with the
// cases published by the service once it records them; the service runs the same cases on its side.

#if WITH_LOW_LEVEL_TESTS

#include "CoreMinimal.h"

namespace ConfigServiceContractFixtures
{
	struct FCase
	{
		const TCHAR* Name;
		// Request: nullptr Stream means the query has no stream.
		const TCHAR* Channel;
		const TCHAR* Provider;
		const TCHAR* Stream;
		// Response.
		int32 Status;
		const TCHAR* ContentType;
		const TCHAR* ETag;
		const TCHAR* Generation;
		const TCHAR* Layers;
		const TCHAR* StreamResolved;
		const TCHAR* StreamReason;
		const UTF8CHAR* Body;
		// Whether a v1 client applies the response.
		bool bAccepted;
	};

	inline const UTF8CHAR* const NoStreamBody = UTF8TEXT(
		"; ==== layer=global scope=global version=12 sha=1a2b3c4d ====\n"
		"[SubmitTool.General]\n"
		"NewChangelistMessage=Contract global\n"
		"; ==== layer=provider scope=provider:p4 version=4 sha=2b3c4d5e ====\n"
		"[Validator.ContractProvider]\n"
		"bIsDisabled=true\n"
		"; ==== layer=platform scope=platform:windows version=2 sha=3c4d5e6f ====\n"
		"[SubmitTool.Platform]\n"
		"+Values=windows\n");

	inline const UTF8CHAR* const HintStreamBody = UTF8TEXT(
		"; ==== layer=global scope=global version=12 sha=1a2b3c4d ====\n"
		"[SubmitTool.General]\n"
		"NewChangelistMessage=Contract global\n"
		"; ==== layer=provider scope=provider:p4 version=4 sha=2b3c4d5e ====\n"
		"[Validator.ContractProvider]\n"
		"bIsDisabled=true\n"
		"; ==== layer=stream scope=stream://Project/Dev-Feature version=7 sha=4d5e6f70 ====\n"
		"[Validator.ContractStream]\n"
		"StreamName=Dev-Feature\n"
		"; ==== layer=platform scope=platform:windows version=2 sha=3c4d5e6f ====\n"
		"[SubmitTool.Platform]\n"
		"+Values=windows\n");

	inline const UTF8CHAR* const CorrectedStreamBody = UTF8TEXT(
		"; ==== layer=global scope=global version=12 sha=1a2b3c4d ====\n"
		"[SubmitTool.General]\n"
		"NewChangelistMessage=Contract global\n"
		"; ==== layer=provider scope=provider:p4 version=4 sha=2b3c4d5e ====\n"
		"[Validator.ContractProvider]\n"
		"bIsDisabled=true\n"
		"; ==== layer=stream scope=stream://Project/Main version=31 sha=5e6f7081 ====\n"
		"[Validator.ContractStream]\n"
		"StreamName=Main\n"
		"; ==== layer=platform scope=platform:windows version=2 sha=3c4d5e6f ====\n"
		"[SubmitTool.Platform]\n"
		"+Values=windows\n");

	inline const TCHAR* const NoStreamETag = TEXT("\"9f2c1d0e8b7a6f5e4d3c2b1a09f8e7d6c5b4a3928170f6e5d4c3b2a190807060\"");
	inline const TCHAR* const HintStreamETag = TEXT("\"0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f9\"");
	inline const TCHAR* const CorrectedStreamETag = TEXT("\"f0e1d2c3b4a5968778695a4b3c2d1e0ff0e1d2c3b4a5968778695a4b3c2d1e0f\"");
	// sha256 of the empty body.
	inline const TCHAR* const EmptyETag = TEXT("\"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\"");

	inline const FCase Cases[] =
	{
		{ TEXT("NoStream"), TEXT("live"), TEXT("p4"), nullptr,
			200, TEXT("text/plain; charset=utf-8"), NoStreamETag, TEXT("42"), TEXT("global@12,provider:p4@4,platform:windows@2"), TEXT("none"), TEXT("default"), NoStreamBody, true },
		{ TEXT("HintStream"), TEXT("live"), TEXT("p4"), TEXT("//Project/Dev-Feature"),
			200, TEXT("text/plain; charset=utf-8"), HintStreamETag, TEXT("42"), TEXT("global@12,provider:p4@4,stream:Dev-Feature@7,platform:windows@2"), TEXT("Dev-Feature"), TEXT("exact"), HintStreamBody, true },
		{ TEXT("CorrectedStream"), TEXT("live"), TEXT("p4"), TEXT("//Project/Main"),
			200, TEXT("text/plain; charset=utf-8"), CorrectedStreamETag, TEXT("42"), TEXT("global@12,provider:p4@4,stream:Main@31,platform:windows@2"), TEXT("Main"), TEXT("exact"), CorrectedStreamBody, true },
		{ TEXT("HintEqualsVerified"), TEXT("live"), TEXT("p4"), TEXT("//Project/Main"),
			304, TEXT("text/plain; charset=utf-8"), CorrectedStreamETag, TEXT("42"), TEXT("global@12,provider:p4@4,stream:Main@31,platform:windows@2"), TEXT("Main"), TEXT("exact"), UTF8TEXT(""), true },
		{ TEXT("EmptyOverlay"), TEXT("preview"), TEXT("lore"), nullptr,
			200, TEXT("text/plain; charset=utf-8"), EmptyETag, TEXT("43"), TEXT(""), TEXT("none"), TEXT("default"), UTF8TEXT(""), true },
		{ TEXT("UnknownChannel"), TEXT("nightly"), TEXT("p4"), nullptr,
			404, TEXT("application/json"), TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT(""), UTF8TEXT("{\"error\":\"unknown channel\"}"), false },
		{ TEXT("BadProvider"), TEXT("live"), TEXT("svn"), nullptr,
			400, TEXT("application/json"), TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT(""), UTF8TEXT("{\"error\":\"bad provider\"}"), false },
	};
}

#endif // WITH_LOW_LEVEL_TESTS
