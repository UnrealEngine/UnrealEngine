// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "UObject/UnrealType.h"

namespace AudioWidgets
{
	/**
	 * Light wrapper for accessing settings for analyzer rack units. Can be passed by value.
	 */
	template<class SettingsT>
	class TRackUnitSettingsHelper
	{
	public:
		TRackUnitSettingsHelper(const FProperty& InSettingsProperty)
			: SettingsProperty(InSettingsProperty)
		{
		}

		SettingsT& GetRackUnitSettings() const
		{
			UObject* EditorSettingsObject = GetEditorSettingsObject();
			return *(SettingsProperty.ContainerPtrToValuePtr<SettingsT>(EditorSettingsObject));
		}

		void SaveConfig() const
		{
			GetEditorSettingsObject()->SaveConfig();
		}

	private:
		UObject* GetEditorSettingsObject() const
		{
			return SettingsProperty.GetOwnerClass()->GetDefaultObject();
		}

		const FProperty& SettingsProperty;
	};
}
