// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet2/Kismet2NameValidators.h"

class UAnimStateTransitionNode;

/////////////////////////////////////////////////////
// FAnimStateTransitionNodeSharedRulesNameValidator

class FAnimStateTransitionNodeSharedRulesNameValidator : public FStringSetNameValidator
{
public:
	FAnimStateTransitionNodeSharedRulesNameValidator(UAnimStateTransitionNode* InStateTransitionNode);
};

/////////////////////////////////////////////////////
// FAnimStateTransitionNodeSharedCrossfadeNameValidator

class FAnimStateTransitionNodeSharedCrossfadeNameValidator : public FStringSetNameValidator
{
public:
	FAnimStateTransitionNodeSharedCrossfadeNameValidator(UAnimStateTransitionNode* InStateTransitionNode);
};
