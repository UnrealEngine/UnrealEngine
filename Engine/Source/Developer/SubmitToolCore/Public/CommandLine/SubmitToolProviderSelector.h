// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FCmdLineParameters;

enum class ESubmitToolProvider : uint8
{
	Perforce,
	Lore,
};

// Which rule chose the provider.
enum class ESubmitToolProviderReason : uint8
{
	// -provider <perforce|lore>.
	Explicit,
	// -cl, -server, -client or -user given: a Perforce launch (P4V, editor, UGS), even on a root that
	// also holds a Lore marker (a Perforce workspace synced through Lore).
	P4Args,
	// The root holds .lore/config.toml or .urc/config.toml.
	LoreMarker,
	// None of the above.
	Default,
	// SUBMITTOOL_DISABLE_LORE=1 in the environment: Perforce whatever the other rules say.
	Disabled,
	// The root holds the Perforce config file named by P4CONFIG (p4config.txt, .p4config.txt or .p4config
	// when unset): a Perforce workspace that a Lore marker alone would have sent to Lore.
	// P4PORT/P4CLIENT in the environment are not a signal: they are usually machine-wide, not per workspace.
	P4Config,
};

struct FSubmitToolProviderSelection
{
	ESubmitToolProvider Provider = ESubmitToolProvider::Perforce;
	ESubmitToolProviderReason Reason = ESubmitToolProviderReason::Default;
	// A malformed -provider value; the command line is invalid.
	FString ParameterError;
	// -provider lore on a root without a Lore marker; the session cannot start.
	FString SessionError;

	bool IsLore() const { return Provider == ESubmitToolProvider::Lore; }
};

// What the decision reads from the command line, so the table can be tested without one.
struct FSubmitToolProviderInputs
{
	bool bHasProvider = false;
	FString ProviderValue;
	bool bHasChangelist = false;
	bool bHasPerforceConnectionArgs = false;
	bool bRootHasLoreMarker = false;
	FString RootDir;
	// SUBMITTOOL_DISABLE_LORE is set to 1 (or true).
	bool bLoreDisabled = false;
	// This binary can run Lore (the Lore SDK was compiled in).
	bool bLoreSupported = true;
	bool bRootHasP4Config = false;
};

// The single provider decision. The source control construction, the command line rules and the Lore
// config layers all ask it, so they cannot disagree.
class FSubmitToolProviderSelector
{
public:
	// 0. SUBMITTOOL_DISABLE_LORE=1: Perforce. 1. -provider wins (case-insensitive; an invalid value is a
	//    parameter error and the other rules pick the provider). 2. -cl or any of -server/-client/-user:
	//    Perforce. 3. A P4CONFIG file in the root: Perforce. 4. A Lore marker in the root: Lore.
	//    5. Perforce.
	// A Lore pick in a build without Lore support becomes Perforce with a session error.
	static FSubmitToolProviderSelection Select(const FSubmitToolProviderInputs& InInputs);

	// Reads the inputs from InCmdLine and the environment; InRootDir is the -root-dir value.
	static FSubmitToolProviderSelection Select(const FCmdLineParameters& InCmdLine, const FString& InRootDir);

	static const TCHAR* GetProviderName(ESubmitToolProvider InProvider);
	// explicit | p4-args | lore-marker | default | disabled | p4-config
	static const TCHAR* GetReasonName(ESubmitToolProviderReason InReason);
	// "Lore" or "Perforce", for the window title and footer; the reason is logged separately.
	static FString Describe(const FSubmitToolProviderSelection& InSelection);

	// Whether this binary can run Lore. SubmitToolCore does not link the Lore SDK, so the program sets
	// this at startup from its own build flag; tests set it to cover both builds.
	static void SetLoreSupportedInBuild(bool bInSupported);
	static bool IsLoreSupportedInBuild();

	inline static const TCHAR* DisableLoreEnvVar = TEXT("SUBMITTOOL_DISABLE_LORE");
};
