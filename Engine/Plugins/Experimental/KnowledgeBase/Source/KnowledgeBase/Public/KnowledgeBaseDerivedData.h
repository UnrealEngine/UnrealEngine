// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

struct FSoftObjectPath;

namespace UE::KnowledgeBase
{
	/**
	 * Text a provider derives from one saved asset, kept in the Derived Data Cache so a later read, in this session or
	 * the next, costs no asset load.
	 *
	 * The key is InBucket, InVersion, the asset's saved package hash and the saved hashes of its direct hard package
	 * dependencies, so a save or sync of the asset or of what it uses derives again. Change InVersion whenever InDerive
	 * would write different text for the same asset.
	 *
	 * Off the game thread the cache is skipped and InDerive runs every time.
	 *
	 * An asset never saved, or loaded with unsaved edits, is derived each time and not stored, and so is a result
	 * InDerive leaves unset or clears bOutStore for, such as one that also depends on a setting the key does not
	 * cover. InBucket must be alphanumeric and under 64 characters. The console command KnowledgeBase.ClearDerivedData
	 * forgets every stored result.
	 */
	KNOWLEDGEBASE_API TOptional<FString> GetOrDeriveAssetText(const FSoftObjectPath& InAssetPath, FStringView InBucket, const FGuid& InVersion,
		TFunctionRef<TOptional<FString>(bool& bOutStore)> InDerive);
}
