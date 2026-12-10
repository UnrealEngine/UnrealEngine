// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

class UObject;

namespace UE::AnimationValidation::Tests
{
	/**
	 * Content every test may read and none may write, kept alive for the module's lifetime in one /Temp package and released on module shutdown.
	 * A type's fixture file adds its own content on top (a skeleton, sequences) through Keep.
	 */
	namespace Shared
	{
		ANIMATIONVALIDATIONTESTS_API UPackage& Package();
		ANIMATIONVALIDATIONTESTS_API void KeepObject(UObject* Object);

		// Keeps an object alive until Release and hands it back
		template<typename T>
		T* Keep(T* Object)
		{
			KeepObject(Object);

			return Object;
		}

		// A copy of a shared object the holder may write, kept like the original
		template<typename T>
		T* Clone(const T* Source)
		{
			return Keep(DuplicateObject<T>(Source, &Package()));
		}

		// Lets the garbage collector have everything kept; the module's ShutdownModule calls it
		ANIMATIONVALIDATIONTESTS_API void Release();
	}

	template<typename T>
	struct TTestHandle;

	/**
	 * A typed reference to an object a fixture keeps alive; passes as the pointer wherever the engine wants one.
	 * A const handle reaches a const object: content handed out for reading cannot be written through it; Clone hands out a writable copy.
	 * The pointer constructor wraps an object that already exists and has no side effects.
	 */
	template<typename T>
	struct TTestHandleBase
	{
		TTestHandleBase() = default;

		explicit TTestHandleBase(T* InObject)
			: Object(InObject)
		{
		}

		// A copy of the object, kept for the module's lifetime like shared content, for a test that writes what the original forbids
		TTestHandle<T> Clone() const;

		T* operator->()
		{
			return Object.Get();
		}

		const T* operator->() const
		{
			return Object.Get();
		}

		T& operator*()
		{
			return *Object;
		}

		const T& operator*() const
		{
			return *Object;
		}

		operator T*()
		{
			return Object.Get();
		}

		operator const T*() const
		{
			return Object.Get();
		}

		T* Get()
		{
			return Object.Get();
		}

		const T* Get() const
		{
			return Object.Get();
		}

		bool IsValid() const
		{
			return Object != nullptr;
		}

	protected:
		TObjectPtr<T> Object;
	};

	/**
	 * The primary template adds nothing; a type with fixture operations specialises it in its own TestHandles/<Type>TestHandle.h, with the initialisation of a new object as its constructor.
	 * The extra arguments of FFixtureBase::Add go to that constructor.
	 */
	template<typename T>
	struct TTestHandle : TTestHandleBase<T>
	{
		using TTestHandleBase<T>::TTestHandleBase;
	};

	template<typename T>
	TTestHandle<T> TTestHandleBase<T>::Clone() const
	{
		return TTestHandle<T>(Shared::Clone(Object.Get()));
	}
}
