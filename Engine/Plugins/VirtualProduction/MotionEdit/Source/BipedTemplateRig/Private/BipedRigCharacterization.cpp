// Copyright Epic Games, Inc. All Rights Reserved.


#include "BipedRigCharacterization.h"

FBipedHand::FBipedHand()
{
	Thumb.BipedCharacterizationFKChain.Init(NAME_None, 1);
	// Initialize a temp copy of FK chain to then initialize the fingers array 
	FBipedFKChain FKChainTemp;
	FKChainTemp.BipedCharacterizationFKChain.Init(NAME_None, 2);
	
	Digits.Init(FKChainTemp,4);
}

FBipedTemplate::FBipedTemplate()
{
	Root.BipedCharacterizationFKChain.Init(NAME_None, 2);
	Spine.BipedCharacterizationFKChain.Init(NAME_None, 2);
	Neck.BipedCharacterizationFKChain.Init(NAME_None, 2);
	LeftShoulder.BipedCharacterizationFKChain.Init(NAME_None, 1);
	RightShoulder.BipedCharacterizationFKChain.Init(NAME_None, 1);
	LeftFoot.BipedCharacterizationFKChain.Init(NAME_None, 1);
	RightFoot.BipedCharacterizationFKChain.Init(NAME_None, 1);
}
