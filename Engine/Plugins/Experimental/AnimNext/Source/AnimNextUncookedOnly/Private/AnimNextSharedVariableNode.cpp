// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextSharedVariableNode.h"
#include "Variables/AnimNextSharedVariables.h"

FString UAnimNextSharedVariableNode::GetNodeSubTitle() const
{
	switch (Type)
	{
	case EAnimNextSharedVariablesType::Asset:
		return Asset ? Asset->GetFName().ToString() : FString();
	case EAnimNextSharedVariablesType::Struct:
		return Struct ? Struct->GetDisplayNameText().ToString(): FString();
	}
	return FString();
}
