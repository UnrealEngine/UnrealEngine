// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "Chaos/ChaosLogUtil.h"
#include "TestHarness.h"

#include <string>

namespace Catch 
{
	// todo(ccailalud) - add string making functions 
	/*template<>
	struct StringMaker<Chaos::FRotation3>
	{
		static std::string convert(Chaos::FRotation3 const& Value) { return std::string(TCHAR_TO_UTF8(*Chaos::ToString(Value))); }
	};

	template<>
	struct StringMaker<Chaos::FRotation3f>
	{
		static std::string convert(Chaos::FRotation3f const& Value) { return std::string(TCHAR_TO_UTF8(*Chaos::ToString(Value))); }
	};

	template<>
	struct StringMaker<Chaos::FVec3>
	{
		static std::string convert(Chaos::FVec3 const& Value) { return std::string(TCHAR_TO_UTF8(*Chaos::ToString(Value))); }
	};

	template<>
	struct StringMaker<Chaos::FVec3f>
	{
		static std::string convert(Chaos::FVec3f const& Value) { return std::string(TCHAR_TO_UTF8(*Chaos::ToString(Value))); }
	};

	template<>
	struct StringMaker<FVector3d>
	{
		static std::string convert(FVector3d const& Value) { return StringMaker<Chaos::FVec3>::convert(Chaos::FVec3(Value)); }
	};

	template<>
	struct StringMaker<FVector3f>
	{
		static std::string convert(FVector3f const& Value) { return StringMaker<Chaos::FVec3f>::convert(Chaos::FVec3f(Value)); }
	};*/
}