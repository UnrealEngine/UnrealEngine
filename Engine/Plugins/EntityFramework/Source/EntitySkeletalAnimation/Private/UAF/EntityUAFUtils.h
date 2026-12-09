// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterfaceInstance.h"
#include "Templates/Function.h"

#define UE_API ENTITYSKELETALANIMATION_API

namespace verse
{
	class modifier;
}

namespace UE::UAF
{

struct FEntityUtils
{
	using FDependencyVisitorFunc = TFunctionRef<void(TInterfaceInstance<verse::modifier> InPrerequisite, TInterfaceInstance<verse::modifier> InSubsequent)>;

	// Call the visitor function on the modifier and its dependencies, in dependency order
	UE_API static void VisitModifierDependencies(TInterfaceInstance<verse::modifier> InModifier, FDependencyVisitorFunc InVisitorFunc);
	
	using FModifierVisitorFunc = TFunctionRef<void(TInterfaceInstance<verse::modifier> InModifier)>;

	enum class EVisitMode
	{
		SkipNonCreated,
		VisitNonCreated,
	};

	// Call the visitor function on the modifier in pre-order (parents before children). 
	// InVisitMode can be used to call the InVisitorFunc on modifiers that have not yet had their LazyCreate() function succeed.
	UE_API static void VisitModifiers(TInterfaceInstance<verse::modifier> InModifier, FModifierVisitorFunc InVisitorFunc, EVisitMode InVisitMode = EVisitMode::SkipNonCreated);

private:
	static void VisitModifierDependenciesInternal(TInterfaceInstance<verse::modifier> InPrerequisite, TOptional<TInterfaceInstance<verse::modifier>> InSubsequent, FEntityUtils::FDependencyVisitorFunc InVisitorFunc);
};

}

#undef UE_API