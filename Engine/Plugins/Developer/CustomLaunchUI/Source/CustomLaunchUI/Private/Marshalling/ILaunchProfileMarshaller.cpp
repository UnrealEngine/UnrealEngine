// Copyright Epic Games, Inc. All Rights Reserved.

#include "Marshalling/ILaunchProfileMarshaller.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"

namespace CustomLaunchUI
{
	static TArray<TSharedPtr<ILaunchProfileMarshallerFactory>> GMarshallerFactories;
	static FCriticalSection GMarshallerFactoriesCS;



	class FEmptyProfileMarshaller : public ILaunchProfileMarshaller
	{
	public:
		FEmptyProfileMarshaller(const ILauncherProfilePtr& InProfile, TSharedRef<FModel> InModel)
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

		virtual bool AllowExtensionsUI() const override
		{
			return false;
		}

	protected:
		FLaunchProfileTreeDataRef TreeData;
	};





	void RegisterMarshallerFactory( TSharedRef<ILaunchProfileMarshallerFactory> MarshallerFactory )
	{
		FScopeLock Lock(&GMarshallerFactoriesCS);

		GMarshallerFactories.Add(MarshallerFactory);
		GMarshallerFactories.Sort( []( TSharedPtr<ILaunchProfileMarshallerFactory> A, TSharedPtr<ILaunchProfileMarshallerFactory> B)
		{
			return A->GetPriority() > B->GetPriority();
		});

	}

	void UnregisterMarshallerFactory( TSharedRef<ILaunchProfileMarshallerFactory> MarshallerFactory )
	{
		FScopeLock Lock(&GMarshallerFactoriesCS);

		GMarshallerFactories.Remove(MarshallerFactory);
	}


	TSharedRef<ILaunchProfileMarshaller> CreateMarshaller( const ILauncherProfilePtr& InProfile, TSharedRef<FModel> InModel )
	{
		if (InProfile.IsValid())
		{
			EProfileType ProfileType = InModel->GetProfileType(InProfile.ToSharedRef());

			FScopeLock Lock(&GMarshallerFactoriesCS);

			// find a marshaller that can handle this profile
			for (const TSharedPtr<ILaunchProfileMarshallerFactory>& Factory : GMarshallerFactories)
			{
				if (!Factory->IsProfileTypeSupported(ProfileType))
				{
					continue;
				}

				TSharedPtr<ILaunchProfileMarshaller> Marshaller = Factory->TryCreateMarshaller(InProfile.ToSharedRef(), InModel);
				if (Marshaller.IsValid())
				{
					Marshaller->Construct();

					if (Marshaller->AllowExtensionsUI())
					{
						Marshaller->GetProfileTree()->CreateExtensionsUI();
					}

					return Marshaller.ToSharedRef();
				}
			}
		}

		// cannot marshall
		TSharedRef<ILaunchProfileMarshaller> EmptyMarshaller = MakeShared<FEmptyProfileMarshaller>(InProfile, InModel);
		EmptyMarshaller->Construct();
		return EmptyMarshaller;
	}
}

