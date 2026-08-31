// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Object.h"

#include "VerseStmLibrary.generated.h"

#define UE_API VERSENATIVE_API

class UFunction;

namespace UE::Verse
{
	/** Whether creator-authored (non-Epic) Verse code is forbidden from running in this process context. */
	UE_API bool IsUserVerseCodeDisallowed();
}

// Thise type is used as a stand-in for unknown element types in the below CustomThunk signatures.
// The signatures of these generic CustomThunk functions aren't used in the compiled code, and are
// only written here for the benefit of the reader.
USTRUCT()
struct FakeType
{
	GENERATED_BODY()
};

UCLASS(MinimalAPI)
class UVerseStmLibrary : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(CustomThunk) static UE_API /*void*/ void StmEnabled();
	UFUNCTION(CustomThunk) static UE_API /*void*/ void StmBegin();
	UFUNCTION(CustomThunk) static UE_API /*void*/ void StmRollback();
	UFUNCTION(CustomThunk) static UE_API /*void*/ void StmCommit();
	UFUNCTION(CustomThunk) static UE_API /*FReferenceProperty*/ void StmSave(const FakeType& Property);
	UFUNCTION(CustomThunk) static UE_API /*void*/ void StmEnterFrame();
	UFUNCTION(CustomThunk) static UE_API /*void*/ void StmLeaveFrame();

	DECLARE_FUNCTION(execStmEnabled);
	DECLARE_FUNCTION(execStmBegin);
	DECLARE_FUNCTION(execStmRollback);
	DECLARE_FUNCTION(execStmCommit);
	DECLARE_FUNCTION(execStmSave);
	DECLARE_FUNCTION(execStmEnterFrame);
	DECLARE_FUNCTION(execStmLeaveFrame);
};

#undef UE_API
