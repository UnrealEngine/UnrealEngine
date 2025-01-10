// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"

#include "Templates/SharedPointer.h"

class FReply;
class IDetailCategoryBuilder;
class IDetailGroup;
class IDetailLayoutBuilder;
class IPropertyHandle;
class SGridPanel;
class SWidget;
class UMediaPlayer;
class UMediaStream;
enum class ECheckBoxState : uint8;
struct FMediaStreamSource;

/**
 * Implements a details view customization for the UMediaStreamComponent class.
 */
class FMediaStreamSourceCustomization : public IPropertyTypeCustomization
{
public:
	/**
	 * Creates an instance of this class.
	 *
	 * @return The new instance.
	 */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance()
	{
		return MakeShared<FMediaStreamSourceCustomization>();
	}

	FMediaStreamSourceCustomization();
	virtual ~FMediaStreamSourceCustomization() override = default;

	//~ Begin IPropertyTypeCustomization
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
	//~ End IPropertyTypeCustomization

private:
	TSharedPtr<IPropertyHandle> PropertyHandle;

	void AddSourceSchemeSelector(IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils);

	void AddSourceSchemeSelectRow(TSharedRef<SGridPanel> InContainer, int32 InRow, const FName& InName);

	ECheckBoxState GetSourceCheckBoxState(FName InSourceScheme) const;
	void OnSourceCheckBoxStateChanged(ECheckBoxState InState, FName InSourceScheme);

	FReply OnSourceSchemeButtonClicked(const FName& InSourceScheme);

	void AddSchemeCustomizations(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils);
};
