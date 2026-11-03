// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

struct FFrame;
class UMovieScene;
class UMovieSceneSequence;
class UObject;

namespace UE::ControlRigEditor::Scripting
{
	/** Raises a script error, or logs it as an error when no script frame is active. */
	void RaiseError(const FString& Message);

	/** Raises a script error only when called from a script; native callers such as editor UI stay silent. */
	void RaiseErrorIfScripted(const FString& Message);

	/** Whether the current call came from a script or runs inside an FScopedErrorCapture, such as deferred async work. */
	bool IsScriptCall();

	/**
	 * While in scope, RaiseError and RaiseErrorIfScripted record their messages here instead of raising or logging them.
	 * Scopes nest and the innermost one records. Game thread only.
	 */
	class FScopedErrorCapture
	{
	public:
		FScopedErrorCapture();
		~FScopedErrorCapture();
		FScopedErrorCapture(const FScopedErrorCapture&) = delete;
		FScopedErrorCapture& operator=(const FScopedErrorCapture&) = delete;

		bool HasErrors() const
		{
			return !Errors.IsEmpty();
		}

		/** The recorded messages joined by newlines. */
		FString GetErrors() const;

		/** Whether no script frame has been pushed since the scope began. */
		bool IsAtScopeFrame() const;

	private:
		friend void RaiseError(const FString& Message);

		FScopedErrorCapture* Outer = nullptr;
		/** The script frame on top when the scope began; errors raised under a newer script frame are not captured. */
		const FFrame* ScriptFrame = nullptr;
		TArray<FString> Errors;
	};

	/** Raises "<FunctionName>: <Message>" and returns false when Object is null. */
	bool CheckNotNull(const UObject* Object, const TCHAR* FunctionName, const TCHAR* Message);

	/** Raises and returns false when Object is null, not visible to scripting, or, if bRequireWritable, read-only or locked. */
	bool CheckAccess(const UObject* Object, bool bRequireWritable, const TCHAR* FunctionName, const TCHAR* NullMessage);

	/** Returns the sequence's movie scene; raises and returns null when the sequence is null, inaccessible, or has no movie scene. */
	UMovieScene* CheckMovieScene(const UMovieSceneSequence* Sequence, bool bRequireWritable, const TCHAR* FunctionName);
}
