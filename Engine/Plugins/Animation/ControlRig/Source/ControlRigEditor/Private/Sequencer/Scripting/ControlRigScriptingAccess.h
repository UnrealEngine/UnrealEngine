// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

class UMovieScene;
class UMovieSceneSequence;
class UObject;

namespace UE::ControlRigEditor::Scripting
{
	/** Raises a script error, or logs it as an error when no script frame is active. */
	void RaiseError(const FString& Message);

	/** Raises a script error only when called from a script; native callers such as editor UI stay silent. */
	void RaiseErrorIfScripted(const FString& Message);

	/** Raises "<FunctionName>: <Message>" and returns false when Object is null. */
	bool CheckNotNull(const UObject* Object, const TCHAR* FunctionName, const TCHAR* Message);

	/** Raises and returns false when Object is null, not visible to scripting, or, if bRequireWritable, read-only or locked. */
	bool CheckAccess(const UObject* Object, bool bRequireWritable, const TCHAR* FunctionName, const TCHAR* NullMessage);

	/** Returns the sequence's movie scene; raises and returns null when the sequence is null, inaccessible, or has no movie scene. */
	UMovieScene* CheckMovieScene(const UMovieSceneSequence* Sequence, bool bRequireWritable, const TCHAR* FunctionName);
}
