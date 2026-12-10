// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "Input/Reply.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FObjectProperty;
class IDetailChildrenBuilder;
class IPropertyHandle;
class IPropertyUtilities;
class UClass;
struct FSolBuildResults;

class FVerseAssetCustomizationBase : public IPropertyTypeCustomization
{
public:
	virtual ~FVerseAssetCustomizationBase();

protected:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	/**
	 * Determines which verse::asset classes this property accepts. Resets both outputs.
	 */
	virtual void GetSupportedVerseAssetClasses(
		const FObjectProperty* ObjectProperty,
		const TArray<void*>& RawData,
		TArray<TObjectKey<UClass>>& OutBaseClasses,
		TArray<UClass*>& OutAllClasses) const = 0;

private:
	/** What an assignment does with editable parameters the slot already has. */
	enum class EParameterCarryOver : uint8
	{
		Drop,					// The reassignment exists specifically to remove parameters (used by Reset Parameters button).
		PreserveMatching,		// Keep parameters enabled if the incoming material shares any, and carry those values across.
	};

	void OnAssetPicked(const FAssetData& AssetData) const;
	bool TryApplyAsset(const FAssetData& AssetData, const FText& TransactionText, EParameterCarryOver CarryOver) const;

	/**
	 * Reads the wrapper class and asset path shared by the whole selection.  Fails on a mixed selection, on a null wrapper
	 * (pointing to a base Verse class), and on anything that is not a material (textures also use this customization, but
	 * don't support editable parameters, which this utility function is designed to gate).
	 *
	 * If bOutMixedClasses is provided, a selection sharing the asset but not the wrapper class (some slots with parameters
	 * enabled, some without) succeeds instead, setting *bOutMixedClasses and leaving OutWrapperClass null.
	 */
	bool TryGetUniformWrapperState(FSoftObjectPath& OutAssetPath, const UClass*& OutWrapperClass, bool* bOutMixedClasses = nullptr) const;

	/**
	 * Adds the "Enable Parameters" row for a material slot that points to the base Verse material class, as opposed to the
	 * asset's reflected class, and thus currently doesn't expose parameters.  When the material has no reflected class
	 * (needs a Verse compile), the button is disabled, and carries a warning icon.  Returns true for the disabled case,
	 * so the caller can refresh the UX following a Verse compile.
	 *
	 * A mixed selection, where only some slots have parameters enabled, also gets the row, with its label marked by an
	 * asterisk and a reset-to-default that removes parameters from every selected slot.
	 */
	bool AddBaseClassWrapperRow(const TSharedRef<IPropertyHandle>& InPropertyHandle, IDetailChildrenBuilder& ChildBuilder) const;

	/** One-shot: rebuilds the panel so a disabled Enable Parameters row picks up a reflected class from the new compile. */
	void OnVerseBuildComplete(const TSharedRef<FSolBuildResults>& BuildResults);
	void UnsubscribeFromVerseBuildComplete();
	FReply OnUpgradeWrapperClicked(FAssetData AssetData, TWeakObjectPtr<UClass> ReflectedClass) const;

	/** Inverse of the Enable Parameters button: reverts the slot to the base Verse material class, removing every parameter. */
	void OnResetParametersClicked() const;

	void OnCopy() const;
	void OnPaste() const;
	bool OnCanPaste() const;
	bool TryResolveClipboardAsset(FAssetData& OutAssetData) const;

	TSharedPtr<IPropertyHandle> PropertyHandle;
	TSharedPtr<IPropertyHandle> AssetPropertyHandle;
	TArray<TObjectKey<UClass>> VerseAssetBaseClasses;

	/** Used to rebuild the panel after the upgrade button swaps a wrapper's class, so the parameter rows appear. */
	TWeakPtr<IPropertyUtilities> PropertyUtils;

	/** Set only while a disabled Enable Parameters row is showing, see OnVerseBuildComplete. */
	FDelegateHandle VerseBuildCompleteHandle;

	/** Memoized TryResolveClipboardAsset state, invalidated by a clipboard change or by CustomizeHeader running again. */
	mutable FString CachedClipboardText;
	mutable FAssetData CachedClipboardAssetData;
	mutable bool bCachedClipboardCanPaste = false;
	mutable bool bHasCachedClipboardResult = false;
};
