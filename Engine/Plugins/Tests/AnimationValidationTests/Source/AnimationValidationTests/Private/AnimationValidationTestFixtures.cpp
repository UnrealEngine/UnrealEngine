// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationTestFixtures.h"

#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::AnimationValidation::Tests
{
	namespace Shared
	{
		namespace Private
		{
			struct FContent
			{
				TStrongObjectPtr<UPackage> Package;
				TArray<TStrongObjectPtr<UObject>> Kept;
			};

			static FContent& GetContent()
			{
				static FContent Content;

				return Content;
			}
		}

		UPackage& Package()
		{
			Private::FContent& Content = Private::GetContent();
			if (!Content.Package.IsValid())
			{
				Content.Package.Reset(FFixtureBase::MakePackage(TEXT("Shared")));
			}

			return *Content.Package;
		}

		void KeepObject(UObject* Object)
		{
			Private::GetContent().Kept.Emplace(Object);
		}

		void Release()
		{
			Private::FContent& Content = Private::GetContent();
			for (TStrongObjectPtr<UObject>& Object : Content.Kept)
			{
				Object->ClearFlags(FFixtureBase::AssetFlags);
				Object->MarkAsGarbage();
			}
			Content.Kept.Empty();

			if (Content.Package.IsValid())
			{
				Content.Package->MarkAsGarbage();
				Content.Package.Reset();
			}
		}
	}

	UPackage* FFixtureBase::MakePackage(const TCHAR* Name)
	{
		return CreatePackage(*FString::Printf(TEXT("/Temp/AnimationValidationTests/%s_%s"), Name, *FGuid::NewGuid().ToString(EGuidFormats::Short)));
	}

	FFixtureBase::FFixtureBase(const TCHAR* PackageName)
		: Package(MakePackage(PackageName))
	{
	}

	FFixtureBase::~FFixtureBase()
	{
		Destroy();
	}

	void FFixtureBase::Destroy()
	{
		for (const TObjectPtr<UObject>& Object : Created)
		{
			Object->ClearFlags(AssetFlags);
			Object->MarkAsGarbage();
		}
		Created.Reset();

		if (Package)
		{
			Package->MarkAsGarbage();
			Package = nullptr;
		}
	}

	void FFixtureBase::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(Package);
		Collector.AddReferencedObjects(Created);
	}

	FString FFixtureBase::GetReferencerName() const
	{
		return TEXT("UE::AnimationValidation::Tests::FFixtureBase");
	}
}
