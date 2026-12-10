// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "uLang/Common/Algo/AllOf.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/HashTable.h"
#include "uLang/Common/Containers/HashTraits.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Containers/Set.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Templates/Storage.h"
#include "uLang/Common/Text/Symbol.h"

namespace Verse {}

namespace VerseLegacy
{
	using namespace uLang;
	using uLang::GetTypeHash;
	using uLang::HashCombineFast;
	using uLang::TArray;
	using uLang::TGuardValue;
	using uLang::TKeyValuePair;
	using uLang::TMap;
	using uLang::TOptional;
	using uLang::TSet;

	namespace Algo = uLang::Algo;
}

namespace VerseLegacy::Verse
{
	using namespace ::Verse;
}
