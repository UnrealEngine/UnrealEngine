// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"

#define UE_API ENTITYSEQUENCEREDITOR_API

class FMenuBuilder;
class SWidget;
class UMovieSceneSequence;
class UMovieSceneVerseEventSection;
struct FMovieSceneVerseEventPayload;
struct FVerseFunctionDescriptor;

/**
 * Details view customization for a Verse event keyframe.
 */
class FMovieSceneVerseEventCustomization : public IPropertyTypeCustomization
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();
	static TSharedRef<IPropertyTypeCustomization> MakeInstance(UMovieSceneVerseEventSection* InSection);

	// IPropertyTypeCustomization interface
	UE_API virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	UE_API virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

private:

	TSharedRef<SWidget> GetEndpointMenuContent();
	const FSlateBrush* GetEndpointIcon() const;
	FText GetEndpointName() const;
	void ExecuteBindToEndpoint(FVerseFunctionDescriptor FuncDesc);

	void GetEditSections(TArray<UMovieSceneVerseEventSection*>& OutEditSections) const;
	UMovieSceneSequence* GetCommonSequence() const;

	enum ECommonPayloadResult { None, Success, MultipleValues };
	ECommonPayloadResult GetCommonEventPayload(FMovieSceneVerseEventPayload& OutPayload) const;

private:

	struct FSequenceData
	{
		TArray<UObject*> EditObjects;
		TArray<void*> RawData;
	};
	using FSequenceDataMap = TMap<UMovieSceneSequence*, FSequenceData>;

	/** The property handle we're reflecting */
	TSharedPtr<IPropertyHandle> PropertyHandle;

	/** Property utilities for the property we're editing */
	TSharedPtr<IPropertyUtilities> PropertyUtilities;

	/** Externally supplied section that the event(s) we're reflecting reside within */
	TWeakObjectPtr<UMovieSceneVerseEventSection> WeakExternalSection;
};

#undef UE_API

