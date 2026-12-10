// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "SubsonicActionEventViewCustomization.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

struct FAssetData;


namespace UE::Subsonic::Editor
{
	/**
	 * Picks the asset an action member holds, in the action's row header (see SubsonicActionHeader.h): an object member,
	 * or a set of objects while it holds no more than one, which a pick replaces. A set holding more lists its assets for
	 * the Inspector to edit, and a member a parameter drives names the parameter. Each pick is one undo entry.
	 */
	class SSubsonicActionAssetPicker : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicActionAssetPicker) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)

			// The member's action-relative path (see BindingUtils::MakePathName).
			SLATE_ARGUMENT(FName, PropertyPath)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		// The widget switcher's slots, in order.
		enum class EMode : uint8
		{
			Picker,
			List,
			Bound
		};

		EMode GetMode() const;
		int32 GetModeIndex() const;
		FString GetObjectPath() const;
		FText GetListText() const;
		FText GetBoundText() const;
		FText GetBoundToolTipText() const;
		void HandleObjectChanged(const FAssetData& AssetData);

		FActionEventViewContext Context;
		FName PropertyPath;
	};
} // namespace UE::Subsonic::Editor
