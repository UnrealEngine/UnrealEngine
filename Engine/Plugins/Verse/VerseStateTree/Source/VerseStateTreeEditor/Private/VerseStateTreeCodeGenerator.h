// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTree.h"

namespace UE::VerseStateTree
{

class FCodeGenerator
{
public:
	static FString Generate(TNotNull<const UStateTree*> StateTree);
};

}
