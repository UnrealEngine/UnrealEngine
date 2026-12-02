// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

class FPropertyRestriction;
class FReply;
class IDetailCategoryBuilder;
class IPropertyHandle;
class UClass;

class FMeshPaintModeSettingsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

class FMeshPaintingSettingsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

protected:
	FReply OnSwapColorsClicked(TSharedRef<IPropertyHandle> PaintColor, TSharedRef<IPropertyHandle> EraseColor);
};

class FVertexPaintingSettingsCustomization : public FMeshPaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

class FVertexColorPaintingSettingsCustomization : public FVertexPaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

class FVertexWeightPaintingSettingsCustomization : public FVertexPaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

protected:
	/** Property restriction applied to blend paint enum dropdown box */
	TSharedPtr<FPropertyRestriction> BlendPaintEnumRestriction;

	/** Callback for when texture weight type changed so we can update restrictions */
	void OnTextureWeightTypeChanged(TSharedRef<IPropertyHandle> WeightTypeProperty, TSharedRef<IPropertyHandle> PaintWeightProperty, TSharedRef<IPropertyHandle> EraseWeightProperty);
};

class FTexturePaintingSettingsCustomization : public FMeshPaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

class FTextureColorPaintingSettingsCustomization : public FTexturePaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();
	
	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/** What the details of the stroke based paint tools share: the same color and channel rows as the other paint tools. */
class FStrokePaintingSettingsCustomization : public IDetailCustomization
{
protected:
	/**
	 * Adds the paint and erase color rows with the swap button, and the row of the color channels.
	 * @param InPropertiesClass	The properties class that declares PaintColor, EraseColor and the bWrite channels.
	 */
	void AddColorRows(IDetailLayoutBuilder& DetailLayout, IDetailCategoryBuilder& InOutColorCategory, UClass* InPropertiesClass);

	/** Makes the reset of Radius set the radius suggested for the current targets. */
	void OverrideRadiusReset(IDetailLayoutBuilder& DetailLayout);

	FReply OnSwapColorsClicked(TSharedRef<IPropertyHandle> InPaintColor, TSharedRef<IPropertyHandle> InEraseColor);
};

/** Details of the stroke based texture color paint tool. */
class FTextureStrokePaintingSettingsCustomization : public FStrokePaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/** Details of the stroke based vertex color paint tool. */
class FVertexColorStrokePaintingSettingsCustomization : public FStrokePaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/** Details of the stroke based vertex weight paint tool. */
class FVertexWeightStrokePaintingSettingsCustomization : public FStrokePaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/** Details of the world channel paint tool. */
class FWorldChannelStrokePaintingSettingsCustomization : public FStrokePaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

class FTextureAssetPaintingSettingsCustomization : public FTexturePaintingSettingsCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/**
 * Details of the stroke based texture asset paint tool: the UV channel and paint texture rows.
 * The other rows come from FTextureStrokePaintingSettingsCustomization, registered for the base properties class.
 */
class FTextureAssetStrokePaintingSettingsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};