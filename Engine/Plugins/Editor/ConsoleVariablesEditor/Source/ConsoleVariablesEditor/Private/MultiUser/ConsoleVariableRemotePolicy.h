// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class IConsoleObject;
class IConsoleVariable;

namespace UE::ConsoleVariables::MultiUser::Private
{

/** Result of evaluating a console variable change received from a remote Multi-User client. */
enum class ERemoteConsoleVariableVerdict : uint8
{
	/** The change targets a registered, writable, non-denied console variable and may be applied. */
	Allowed,

	/** The name is empty or contains whitespace / control characters and cannot be a console variable name. */
	InvalidName,

	/** The name does not resolve to a registered console variable (unknown name, console command, exec handler...). */
	NotAConsoleVariable,

	/** The console variable is flagged ECVF_ReadOnly. */
	ReadOnly,

	/** The console variable is flagged ECVF_Cheat and remote cheat changes have not been opted into. */
	Cheat,

	/** The console variable matches the built-in or the project-configured deny list. */
	Denied
};

/** Returns a short human readable description of the verdict, for logging. */
const TCHAR* LexToString(ERemoteConsoleVariableVerdict InVerdict);

/**
 * Console variables (or name patterns, a trailing '*' denotes a case-insensitive prefix match) that are never applied
 * when received from a remote Multi-User client because their value is executed as a command, opens a command/remote
 * control channel, or relaxes an editor security gate. Always enforced; projects can extend it with
 * UConsoleVariablesEditorProjectSettings::MultiUserRemoteDeniedConsoleVariables.
 */
TConstArrayView<const TCHAR*> GetBuiltInRemoteDeniedConsoleVariables();

/**
 * Returns a copy of a name received from a remote Multi-User client that is safe to log: control characters are
 * replaced and overly long names are truncated, so a peer cannot forge or flood log lines.
 */
FString SanitizeRemoteNameForLog(FStringView InName);

/**
 * Decides whether a console variable change received from a remote Multi-User client may be applied locally.
 * Remote changes are only ever applied through IConsoleVariable::Set; anything that is not a registered console
 * variable is refused so that the network can never reach GEngine->Exec or other command handlers.
 */
struct FRemoteConsoleVariablePolicy
{
	/** Additional deny patterns (same syntax as the built-in list). The built-in list is always applied. */
	TArray<FString> AdditionalDeniedPatterns;

	/** If true, remote changes to ECVF_Cheat console variables are applied. */
	bool bAllowCheatConsoleVariables = false;

	/** Builds the policy from UConsoleVariablesEditorProjectSettings. */
	static FRemoteConsoleVariablePolicy FromProjectSettings();

	/** Evaluates the change, looking the console object up by name in the console manager. */
	ERemoteConsoleVariableVerdict Evaluate(FStringView InName) const;

	/** Evaluates the change against an already resolved console object (nullptr if unregistered). */
	ERemoteConsoleVariableVerdict Evaluate(FStringView InName, IConsoleObject* InConsoleObject) const;

	/**
	 * Looks the console object up by name and returns the console variable a remote change may be applied to, or
	 * nullptr if the change is refused. OutVerdict always receives the reason.
	 */
	[[nodiscard]] IConsoleVariable* ResolveAllowedVariable(FStringView InName, ERemoteConsoleVariableVerdict& OutVerdict) const;

	/** Returns true if InName matches the built-in or additional deny patterns. */
	bool IsDenied(FStringView InName) const;
};

}
