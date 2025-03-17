// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "MetaHumanBodyType.h"
#include "Widgets/Views/STileView.h"

class UMetaHumanCharacterEditorLegacyBodyToolProperties;

struct FMetaHumanCharacterLegacyBodyType
{
	EMetaHumanBodyType MetaHumanBodyType;
	const FSlateBrush* ThumbnailBrush;

	FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType InMetaHumanBodyType, const FSlateBrush* InThumbnailBrush)
		: MetaHumanBodyType(InMetaHumanBodyType)
		, ThumbnailBrush(InThumbnailBrush)
	{}
};


/**
 * Detail Customization for properties of the Legacy Body Tool. This is mainly used to create
 * a custom widget for the legacy body type
 */

class FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization : public IDetailCustomization
{
public:
	FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization();

	static TSharedRef<IDetailCustomization> MakeInstance();

	//~Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	//~End IDetailCustomization interface

private:
	void UpdateSubRangeByHeight(UMetaHumanCharacterEditorLegacyBodyToolProperties* LegacyBodyProperties);

	TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>> GetBodyTypeSubRangeByHeight(TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>>& BodyTypesFullRange, int32 Height);

	/** A list of all available body types */
	TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>> BodyTypes;
	/** A subset (based on the selected height) of body types shown as thumbnails that the user can select */
	TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>> BodyTypeSubRangeByHeight;
	/** TileView container, allowing for swapping thumbnails on height slider move after the widgets has beein constructed **/
	TSharedPtr<STileView<TSharedPtr<FMetaHumanCharacterLegacyBodyType>>> TileWidget;
	static const int32 BodyTypeSubRangeSize;
};