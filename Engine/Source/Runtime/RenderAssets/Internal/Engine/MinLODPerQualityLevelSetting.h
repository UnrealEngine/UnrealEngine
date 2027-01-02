// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::RenderAssets
{

/**
 * The project's choice between per-platform and per-quality-level MinLOD for one type of mesh. It points at the owner's
 * property while the owner is alive, so config reloads, hotfixes and edits to the property are seen at once.
 */
class FMinLODPerQualityLevelSetting
{
public:
	/** True when there is an owner and its property is set. */
	bool IsEnabled() const
	{
		return Property && *Property;
	}

	void Set(const bool* InProperty)
	{
		Property = InProperty;
	}

	/** Unsets the property if it is still that one, so an owner that goes away can't take away the property of its successor. */
	void Clear(const bool* InProperty)
	{
		if (Property == InProperty)
		{
			Property = nullptr;
		}
	}

private:
	const bool* Property = nullptr;
};

} // namespace UE::RenderAssets
