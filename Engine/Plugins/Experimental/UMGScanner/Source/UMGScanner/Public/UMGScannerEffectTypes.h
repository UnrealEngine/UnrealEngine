// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

#include "UMGScannerEffectTypes.generated.h"

/** The bytecode statement a step comes from. */
UENUM(BlueprintType)
enum class EUMGScannerStepKind : uint8
{
	/** A call to a function that isn't BlueprintPure. */
	Call,
	/** A multicast delegate's Broadcast. Its listeners, read live, follow as child Call steps. */
	Broadcast,
	/** A write to one of the object's own variables. Writes to locals and compiler temporaries aren't steps. */
	SetVariable,
	/** A function bound to a delegate variable of the object. */
	BindDelegate,
	/** A delegate added to a multicast delegate, to run when that delegate broadcasts. Not walked. */
	AddDelegate,
	/** A delegate removed from a multicast delegate. */
	RemoveDelegate,
	/** A multicast delegate cleared of every listener. */
	ClearDelegate,
};

/** Why a Call step's function wasn't walked. */
UENUM(BlueprintType)
enum class EUMGScannerNotWalkedReason : uint8
{
	/** The function has no bytecode: C++, or a native delegate whose function can't be read. */
	Native,
	/** A virtual call whose object isn't known before it runs, so the function it lands on can't be chosen. */
	Unresolved,
	/** The walk reached MaxDepth. */
	MaxDepth,
	/** The answer reached its step limit, so no further function is walked. */
	MaxSteps,
	/** The function is already being walked higher up, or was walked earlier in this answer. */
	AlreadyWalked,
};

/** A value a step passes: a parameter, or the value a variable is set to. */
USTRUCT(BlueprintType)
struct FUMGScannerStepArgument
{
	GENERATED_BODY()

	/** The parameter or variable name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FName Name;

	/**
	 * The value as text. A literal reads as itself (enums by name, objects and classes by their path after the last '/').
	 * Anything else reads as where it comes from: a variable of the object by name, "return of step 3", "Value (parameter)",
	 * or a short expression for a pure call ("IsValid(return of step 3)").
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FString Value;
};

/** One thing a handler does outside its own frame, in execution order. */
USTRUCT(BlueprintType)
struct FUMGScannerEffectStep
{
	GENERATED_BODY()

	/** Index in Steps of the Call or Broadcast step that runs this one, or INDEX_NONE at the top. Always lower than the step's own index. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	int32 ParentIndex = INDEX_NONE;

	/** Calls between the asked function and this step. 0 at the top. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	int32 Depth = 0;

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	EUMGScannerStepKind Kind = EUMGScannerStepKind::Call;

	/** The class that declares the function, delegate or variable, as its path after the last '/'. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FString Class;

	/**
	 * The function called, the delegate broadcast, bound, added to, removed from or cleared, or the variable set.
	 * None for a native delegate whose function can't be read.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FName Name;

	/**
	 * What the step acts on, read the same way as an argument's Value.
	 * Unset when it acts on the object running the code (self), and for static functions.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FString> Target;

	/** The call's parameters in declaration order, the delegate added or removed, or the value a variable is set to. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerStepArgument> Arguments;

	/**
	 * Reached after a branch: whether it runs depends on a condition that isn't evaluated.
	 * Both arms of a branch are marked, also where they join again.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bConditional = false;

	/** Unset when the step's function was walked (its steps follow as children) or the step isn't a call. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<EUMGScannerNotWalkedReason> NotWalked;
};

/** What a function will do when it runs, read from its bytecode without running it. */
USTRUCT(BlueprintType)
struct FUMGScannerEffectList
{
	GENERATED_BODY()

	/** Pre-order: each step's children follow it. The top steps are the functions asked about, each a Call step. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerEffectStep> Steps;
};
