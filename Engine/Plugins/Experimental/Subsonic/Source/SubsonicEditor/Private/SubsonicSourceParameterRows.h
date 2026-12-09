// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/SlateDelegates.h"
#include "Misc/Attribute.h"
#include "PropertyBagDetails.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;
class IPropertyUtilities;
struct FAudioParameter;
struct FInstancedPropertyBag;

namespace UE::Subsonic
{
	struct FAvailableSourceParameter;
}

namespace UE::Subsonic::Editor::SourceParameterRows
{
	DECLARE_DELEGATE_OneParam(FOnRemoveSourceParameter, FName /*SanitizedBagName*/);
	DECLARE_DELEGATE_RetVal_OneParam(bool, FIsSourceParameterResetVisible, FName /*SanitizedBagName*/);
	DECLARE_DELEGATE_OneParam(FOnResetSourceParameter, FName /*SanitizedBagName*/);

	// Per-row callbacks, each keyed by the row's sanitized bag name. Unbound entries are skipped:
	// an unbound IsResetVisible reports no reset, and an unbound OnRemove / OnReset does nothing.
	struct FRowCallbacks
	{
		FOnRemoveSourceParameter OnRemove;
		FIsSourceParameterResetVisible IsResetVisible;
		FOnResetSourceParameter OnReset;
	};

	// Writes DefaultValue into OutBag's entry under SanitizedBagName using the setter that matches the
	// bag descriptor's type (the descriptor's ValueType is the source of truth, not DefaultValue's).
	// No-ops for a container entry, which has no FAudioParameter default to write.
	void ApplyDefaultToBag(FInstancedPropertyBag& OutBag, FName SanitizedBagName, const FAudioParameter& DefaultValue);

	// Removes candidates named in StructHandle's "HiddenSourceParameters" metadata from the grouped
	// candidate set, dropping any group left empty.
	TMap<FName, TArray<FAvailableSourceParameter>> FilterHiddenParameters(const TSharedPtr<IPropertyHandle>& StructHandle, TMap<FName, TArray<FAvailableSourceParameter>> Available);

	// Returns the unsanitized parameter names listed in StructHandle's "HiddenSourceParameters" metadata
	// (a comma-separated list). Empty when the handle is invalid or carries no such metadata.
	TSet<FName> GetHiddenParameterNames(const TSharedPtr<IPropertyHandle>& StructHandle);

	// Returns true when Bag's value under SanitizedBagName differs from DefaultValue, switching on the
	// bag descriptor's ValueType. Returns false for a container entry, which has no scalar value to
	// compare against.
	bool IsBagValueDifferentFromDefault(const FInstancedPropertyBag& Bag, FName SanitizedBagName, const FAudioParameter& DefaultValue);

	// Node builder for a FGeneratorSourceParameterStore::Parameters bag.
	class FSourceParameterBagDetails : public FPropertyBagInstanceDataDetails
	{
	public:
		struct FConstructParams
		{
			TSharedPtr<IPropertyHandle> BagStructProperty;
			TSharedPtr<IPropertyHandle> SourceParametersHandle;
			TSharedPtr<IPropertyUtilities> PropUtils;
			FRowCallbacks Callbacks;
			FOnGetContent OnGetMenuContent;
			TAttribute<bool> IsMenuEnabled;

			FOnGetContent OnGetCustomMenuContent;

			FSlateFontInfo HeaderFont;
		};

		explicit FSourceParameterBagDetails(FConstructParams InParams);

		virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override;
		virtual void AddChildRows(IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties) override;

	private:
		TWeakPtr<IPropertyHandle> SourceParametersHandleWeak;
		FRowCallbacks Callbacks;
		FOnGetContent OnGetMenuContent;
		TAttribute<bool> IsMenuEnabled;
		FOnGetContent OnGetCustomMenuContent;
		FSlateFontInfo HeaderFont;
	};
} // namespace UE::Subsonic::Editor::SourceParameterRows
