// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class USkeleton;

namespace UE::MetaHuman::CrowdEditor
{
	/**
	 * Prompt the user to either select an existing skeleton or create a new one duplicated from
	 * the given template skeleton.
	 *
	 * @param TemplateSkeleton  The template to duplicate when the user chooses "create new"
	 * @param DefaultCreatePath Optional long package path used as the default location in the "create new"
	 *                          save asset dialog
	 * @param OutSkeleton       On success, set to the chosen / created skeleton.
	 * @return true if the user chose or created a satisfactory skeleton.
	 */
	bool PromptForTargetSkeleton(USkeleton* TemplateSkeleton, const FString& DefaultCreatePath, USkeleton*& OutSkeleton);
}
