// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "TestHandles/TestHandle.h"
#include "UObject/GCObject.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

class FReferenceCollector;
class UClass;

namespace UE::AnimationValidation::Tests
{
	/**
	 * Owns one package and every object a test creates in it, as the factories make them (public, standalone, transactional), and keeps them alive until Destroy.
	 * A type's fixture derives from it, runs its standard setup and names the asset under test.
	 */
	struct ANIMATIONVALIDATIONTESTS_API FFixtureBase : public FGCObject
	{
		// What the factories set on a new asset
		static constexpr EObjectFlags AssetFlags = RF_Public | RF_Standalone | RF_Transactional;

		// One package per fixture or per scripted asset, under the fixtures' /Temp root
		static UPackage* MakePackage(const TCHAR* Name);

		explicit FFixtureBase(const TCHAR* PackageName);
		virtual ~FFixtureBase() override;

		FFixtureBase(const FFixtureBase&) = delete;
		FFixtureBase& operator=(const FFixtureBase&) = delete;

		/**
		 * A new object in the fixture package; the extra arguments go to the handle constructor, which initialises the object for its target.
		 * The name and the class are optional: without a name the engine makes one up, without a class the object is a T.
		 */
		template<typename T, typename... ArgTypes>
		TTestHandle<T> Add(ArgTypes&&... Args)
		{
			return Create<T>(Package, T::StaticClass(), NAME_None, Forward<ArgTypes>(Args)...);
		}

		template<typename T, typename... ArgTypes>
		TTestHandle<T> Add(const TCHAR* Name, ArgTypes&&... Args)
		{
			return Create<T>(Package, T::StaticClass(), FName(Name), Forward<ArgTypes>(Args)...);
		}

		template<typename T, typename... ArgTypes>
		TTestHandle<T> Add(const UClass* Class, ArgTypes&&... Args)
		{
			return Create<T>(Package, Class, NAME_None, Forward<ArgTypes>(Args)...);
		}

		template<typename T, typename... ArgTypes>
		TTestHandle<T> Add(const UClass* Class, const TCHAR* Name, ArgTypes&&... Args)
		{
			return Create<T>(Package, Class, FName(Name), Forward<ArgTypes>(Args)...);
		}

		// The same inside another object: a blend profile lives in its skeleton
		template<typename T, typename... ArgTypes>
		TTestHandle<T> AddInside(UObject* Outer, ArgTypes&&... Args)
		{
			return Create<T>(Outer, T::StaticClass(), NAME_None, Forward<ArgTypes>(Args)...);
		}

		template<typename T, typename... ArgTypes>
		TTestHandle<T> AddInside(UObject* Outer, const TCHAR* Name, ArgTypes&&... Args)
		{
			return Create<T>(Outer, T::StaticClass(), FName(Name), Forward<ArgTypes>(Args)...);
		}

		template<typename T, typename... ArgTypes>
		TTestHandle<T> AddInside(UObject* Outer, const UClass* Class, const TCHAR* Name, ArgTypes&&... Args)
		{
			return Create<T>(Outer, Class, FName(Name), Forward<ArgTypes>(Args)...);
		}

		UPackage& GetPackage()
		{
			return *Package;
		}

		template<typename T>
		TTestHandle<T> Adopt(T* Object)
		{
			Created.Add(Object);

			return TTestHandle<T>(Object);
		}

		// The asset the validator runs on
		template<typename T = UObject>
		T* GetAsset()
		{
			return CastChecked<T>(GetAssetObject(), ECastCheckedType::NullAllowed);
		}

		// Clears the asset flags and marks everything created, and the package, as garbage; the destructor calls it, so a call is needed only to release early
		void Destroy();

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;

	protected:
		virtual UObject* GetAssetObject() = 0;

	private:
		// The one creator every Add and AddInside overload resolves to; a plain name so the overloads cannot pick each other
		template<typename T, typename... ArgTypes>
		TTestHandle<T> Create(UObject* Outer, const UClass* Class, const FName Name, ArgTypes&&... Args)
		{
			T* Object = NewObject<T>(Outer, Class, Name, AssetFlags);
			Created.Add(Object);

			return TTestHandle<T>(Object, Forward<ArgTypes>(Args)...);
		}

		TObjectPtr<UPackage> Package;
		TArray<TObjectPtr<UObject>> Created;
	};
}
