// Copyright Epic Games, Inc. All Rights Reserved.

#include "Marshalling/ILaunchProfileMarshaller.h"


static TArray<TSharedPtr<ILaunchProfileMarshallerFactory>> GMarshallerFactories;



class FEmptyProfileMarshaller : public ILaunchProfileMarshaller
{
public:
	FEmptyProfileMarshaller(const ILauncherProfilePtr& InProfile, TSharedRef<CustomLaunchUI::FModel> InModel)
		: TreeData(MakeShared<FLaunchProfileTreeData>(InProfile, InModel, this))
	{
	}
	virtual ~FEmptyProfileMarshaller() = default;

	virtual void Construct() override
	{
	}

	virtual FString GetName() const override
	{
		return TEXT("Empty");
	}

	virtual FLaunchProfileTreeDataRef GetProfileTree() override
	{
		return TreeData;
	}

	virtual void OnPropertyChanged() override
	{
	}

protected:
	FLaunchProfileTreeDataRef TreeData;
};





void ILaunchProfileMarshallerFactory::Register( TSharedRef<ILaunchProfileMarshallerFactory> Marshaller )
{
	GMarshallerFactories.Add(Marshaller);
	GMarshallerFactories.Sort( []( TSharedPtr<ILaunchProfileMarshallerFactory> A, TSharedPtr<ILaunchProfileMarshallerFactory> B)
	{
		return A->GetPriority() > B->GetPriority();
	});

}

void ILaunchProfileMarshallerFactory::Unregister( TSharedRef<ILaunchProfileMarshallerFactory> Marshaller )
{
	GMarshallerFactories.Remove(Marshaller);
}


TSharedRef<ILaunchProfileMarshaller> ILaunchProfileMarshallerFactory::Marshall( const ILauncherProfilePtr& InProfile, TSharedRef<CustomLaunchUI::FModel> InModel )
{
	if (InProfile.IsValid())
	{
		// find a marshaller that can handle this profile
		for (const TSharedPtr<ILaunchProfileMarshallerFactory>& Factory : GMarshallerFactories)
		{
			TSharedPtr<ILaunchProfileMarshaller> Marshaller = Factory->TryCreateMarshaller(InProfile.ToSharedRef(), InModel);
			if (Marshaller.IsValid())
			{
				Marshaller->Construct();
				return Marshaller.ToSharedRef();
			}
		}
	}

	// cannot marshall
	TSharedRef<ILaunchProfileMarshaller> EmptyMarshaller = MakeShared<FEmptyProfileMarshaller>(InProfile, InModel);
	EmptyMarshaller->Construct();
	return EmptyMarshaller;
}

