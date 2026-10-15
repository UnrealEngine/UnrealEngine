// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sequencer/Scripting/ControlRigScriptingAccess.h"

#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "SequencerScriptingAccess.h"
#include "UObject/Stack.h"

namespace UE::ControlRigEditor::Scripting
{
	static FScopedErrorCapture* ActiveErrorCapture = nullptr;

	/** The active capture, unless a script frame has been pushed since it began (a nested script call raises to its own caller). */
	static FScopedErrorCapture* GetCapturingScope()
	{
		if (ActiveErrorCapture && ActiveErrorCapture->IsAtScopeFrame())
		{
			return ActiveErrorCapture;
		}
		return nullptr;
	}

	FScopedErrorCapture::FScopedErrorCapture()
		: Outer(ActiveErrorCapture)
		, ScriptFrame(FFrame::GetThreadLocalTopStackFrame())
	{
		check(IsInGameThread());
		ActiveErrorCapture = this;
	}

	FScopedErrorCapture::~FScopedErrorCapture()
	{
		check(ActiveErrorCapture == this);
		ActiveErrorCapture = Outer;
	}

	FString FScopedErrorCapture::GetErrors() const
	{
		return FString::Join(Errors, TEXT("\n"));
	}

	bool FScopedErrorCapture::IsAtScopeFrame() const
	{
		return IsInGameThread() && ScriptFrame == FFrame::GetThreadLocalTopStackFrame();
	}

	void RaiseError(const FString& Message)
	{
		if (FScopedErrorCapture* Capture = GetCapturingScope())
		{
			Capture->Errors.Add(Message);
			return;
		}
		UE::SequencerScripting::RaiseScriptingChannelError(Message);
	}

	void RaiseErrorIfScripted(const FString& Message)
	{
		if (IsScriptCall())
		{
			RaiseError(Message);
		}
	}

	bool IsScriptCall()
	{
		return GetCapturingScope() != nullptr || FFrame::GetThreadLocalTopStackFrame() != nullptr;
	}

	bool CheckNotNull(const UObject* Object, const TCHAR* FunctionName, const TCHAR* Message)
	{
		if (!Object)
		{
			RaiseError(FString::Printf(TEXT("%s: %s"), FunctionName, Message));
			return false;
		}
		return true;
	}

	bool CheckAccess(const UObject* Object, bool bRequireWritable, const TCHAR* FunctionName, const TCHAR* NullMessage)
	{
		if (!CheckNotNull(Object, FunctionName, NullMessage))
		{
			return false;
		}
		FString Error;
		if (!UE::SequencerScripting::IsObjectAccessibleForScripting(Object, bRequireWritable, Error))
		{
			RaiseError(FString::Printf(TEXT("%s: %s"), FunctionName, *Error));
			return false;
		}
		return true;
	}

	UMovieScene* CheckMovieScene(const UMovieSceneSequence* Sequence, bool bRequireWritable, const TCHAR* FunctionName)
	{
		if (!CheckAccess(Sequence, bRequireWritable, FunctionName, TEXT("The level sequence is null")))
		{
			return nullptr;
		}
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		if (!MovieScene)
		{
			RaiseError(FString::Printf(TEXT("%s: The level sequence has no movie scene"), FunctionName));
			return nullptr;
		}
		if (bRequireWritable && MovieScene->IsReadOnly())
		{
			RaiseError(FString::Printf(TEXT("%s: The level sequence is read-only"), FunctionName));
			return nullptr;
		}
		return MovieScene;
	}
}
