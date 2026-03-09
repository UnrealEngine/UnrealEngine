// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Widgets/SCompoundWidget.h"

class UMaterialInstanceDynamic;

/**
 * 
 */
class SGizmoCursor
	: public SCompoundWidget
	, public FGCObject
{
	SLATE_DECLARE_WIDGET(SGizmoCursor, SCompoundWidget)
	
public:
	SLATE_BEGIN_ARGS(SGizmoCursor)
	{}
		/** Image resource */
		SLATE_ATTRIBUTE(const FSlateBrush*, Image)

		/** Color and opacity */
		SLATE_ATTRIBUTE(FSlateColor, ColorAndOpacity)

		SLATE_ATTRIBUTE(FVector2f, Size) // In Pixels
		SLATE_ATTRIBUTE(float, Rotation) // In Radians
	SLATE_END_ARGS()

	SGizmoCursor();

	void Construct(const FArguments& InArgs);

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;

	/** Sets the size of the cursor widget. This will overwrite any attribute binding present. */
	void SetSize(const FVector2f& InSize);

private:
	TOptional<FVector2D> GetSizeOverride() const;
	TOptional<FSlateRenderTransform> GetImageTransform() const;

private:
	TSlateAttribute<FVector2f> Size;
	TSlateAttribute<float> Rotation;

	/** Brush is used to draw the cursor on SImage */
	TSharedPtr<FSlateBrush> Brush;

	FSoftObjectPath BrushMaterialPath;

	/** Material used to draw the brush texture */
	TObjectPtr<UMaterialInstanceDynamic> BrushMaterial = nullptr;
};
