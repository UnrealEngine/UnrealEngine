// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/LowLevelTest/ChaosTestHarness.h"
#include "Chaos/LowLevelTest/ChaosTestScene.h"
#include "RigidPhysics/RigidTyped.h"

#include <string>

namespace Chaos::LowLevelTest
{
	inline std::string ToStdString(const FString& InString)
	{
		return std::string(TCHAR_TO_UTF8(*InString));
	}
}

namespace Catch
{
	// Convert FRigidTypeId to string for output in Catch2 logs
	template<>
	struct StringMaker<UE::Physics::FRigidTypeId>
	{
		static std::string convert(UE::Physics::FRigidTypeId const& Value) { return Chaos::LowLevelTest::ToStdString(Value.GetTypeName()); }
	};
}

