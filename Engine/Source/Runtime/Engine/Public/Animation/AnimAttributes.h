// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once


#include "UObject/NameTypes.h"

namespace UE::Anim
{

// Built-in attributes that most nodes will share
struct FAttributes
{
	static ENGINE_API const FName Pose;
	static ENGINE_API const FName Curves;
	static ENGINE_API const FName Attributes;
};

}	// namespace UE::Anim
