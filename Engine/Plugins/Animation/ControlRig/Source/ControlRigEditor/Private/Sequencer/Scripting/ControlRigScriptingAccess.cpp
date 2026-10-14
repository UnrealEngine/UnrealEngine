// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sequencer/Scripting/ControlRigScriptingAccess.h"

#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "SequencerScriptingAccess.h"
#include "UObject/Stack.h"

namespace UE::ControlRigEditor::Scripting
{
	void RaiseError(const FString& Message)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(Message);
	}

	void RaiseErrorIfScripted(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			RaiseError(Message);
		}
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
