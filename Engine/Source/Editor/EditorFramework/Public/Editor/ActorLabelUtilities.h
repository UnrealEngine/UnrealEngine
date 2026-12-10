// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

#define UE_API EDITORFRAMEWORK_API

class AActor;
struct FCachedActorLabels;

DECLARE_DELEGATE_ThreeParams(FSetActorLabelUniqueDelegate, AActor*, const FString&, const FCachedActorLabels*);
DECLARE_DELEGATE_ThreeParams(FRenameExistingActorDelegate, AActor*, const FString&, bool);

struct FActorLabelUtilities
{
private:
	FActorLabelUtilities() = delete;

public:
	/**
	 * Given a label, attempts to split this into its alpha/numeric parts.
	 *
	 * @param	InOutLabel	The label to start with, this will only be modified if it ends in a number.
	 * @param	OutIdx		The number which the string ends with, if any.
	 *
	 * @return	true if the label ends with a number.
	 */
	UE_API static bool SplitActorLabel(FString& InOutLabel, int32& OutIdx);

	/**
	 * Assigns a new label to an actor. If the name exists it will be appended with a number to make it unique. Actor labels are only available in development builds.
	 *
	 * @param	Actor					The actor to change the label of
	 * @param	NewActorLabel			The new label string to assign to the actor.  If empty, the actor will have a default label.
	 * @param	InExistingActorLabels	(optional) Pointer to a set of actor labels that are currently in use
	 */
	UE_API static void SetActorLabelUnique(AActor* Actor, const FString& NewActorLabel, const FCachedActorLabels* InExistingActorLabels = nullptr);

	/**
	 * Does an explicit actor rename. In addition to changing the label this will also fix any soft references pointing to it
	 *
	 * @param	Actor					The actor to change the label of
	 * @param	NewActorLabel			The new label string to assign to the actor.  If empty, the actor will have a default label.
	 * @param	bMakeUnique				If true, it will call SetActorLabelUnique, if false it will use the exact label specified
	 */
	UE_API static void RenameExistingActor(AActor* Actor, const FString& NewActorLabel, bool bMakeUnique = false);

	UE_API static FSetActorLabelUniqueDelegate& GetSetActorLabelUniqueDelegate();
	UE_API static FRenameExistingActorDelegate& GetRenameExistingActorDelegate();
};

#undef UE_API
