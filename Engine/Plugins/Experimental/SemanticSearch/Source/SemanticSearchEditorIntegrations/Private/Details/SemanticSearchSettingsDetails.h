// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "IDetailCustomization.h"

namespace UE::SemanticSearch
{

	/**
	 * Customizes USemanticSearchSettings so the audio exclusion regex shows either
	 * the live built-in default (read-only) or the persisted custom text,
	 * depending on RegexPattern, without needing a second stored property.
	 */
	class FSemanticSearchSettingsDetails : public IDetailCustomization
	{
	public:
		virtual ~FSemanticSearchSettingsDetails() override;

		static TSharedRef<IDetailCustomization> MakeInstance();

		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

	private:
		FDelegateHandle EnabledChangedHandle;
	};

}
