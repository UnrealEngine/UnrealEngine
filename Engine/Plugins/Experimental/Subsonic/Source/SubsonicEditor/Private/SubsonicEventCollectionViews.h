// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "SubsonicEventCollection.h"

#include "SubsonicEventCollectionViews.generated.h"


namespace UE::Subsonic::Editor
{
	// Base implementation for Subsonic Collection view wrappers that coincide with edit customizations
	UCLASS(MinimalAPI)
	class USubsonicEventCollectionViewBase : public UObject
	{
		GENERATED_BODY()

	public:

		void SetCollection(USubsonicEventCollection* InCollection) { Collection = InCollection; }
		const USubsonicEventCollection* GetConstCollection() const { return Collection.Get(); }
		USubsonicEventCollection* GetCollection() { return Collection.Get(); }

	private:
		TWeakObjectPtr<USubsonicEventCollection> Collection;
	};

	UCLASS(MinimalAPI)
	class USubsonicParametersView : public USubsonicEventCollectionViewBase
	{
		GENERATED_BODY()
	};

	UCLASS(MinimalAPI)
	class USubsonicEventsView : public USubsonicEventCollectionViewBase
	{
		GENERATED_BODY()
	};

	class FCollectionPropertyCustomizationBase : public IDetailCustomization
	{
	protected:
		FName PropertyName;
		FText HeaderName;

	public:
		// IDetailCustomization interface
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
		// End of IDetailCustomization interface
	};

	class FCollectionParametersDetailCustomization : public FCollectionPropertyCustomizationBase
	{
	public:
		FCollectionParametersDetailCustomization();
	};

	class FCollectionEventsDetailCustomization : public FCollectionPropertyCustomizationBase
	{
	public:
		FCollectionEventsDetailCustomization();
	};
} // namespace UE::Subsonic::Editor