// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "MainLoopStep.h"
#include "Hash/Fnv.h"
#include "Misc/GeneratedTypeName.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

#define UE_API MAINLOOP_API

namespace UE::MainLoop
{

class FLoop;

// What steps get instead of globals. Loops with their own context share nothing through the loop or the context, so
// they can run side by side as long as their steps touch no process globals.
struct FContext
{
	FString CommandLine;
	double DeltaSeconds = 0.0;

	FContext() = default;
	UE_API explicit FContext(FStringView InCommandLine);
	UE_API FContext(int32 ArgC, TCHAR* ArgV[]);
	UE_API ~FContext();

	FContext(const FContext&) = delete;
	FContext& operator=(const FContext&) = delete;

	UE_API bool HasParam(const TCHAR* Param) const;

	UE_API bool GetValue(const TCHAR* Match, int32& OutValue) const;
	UE_API bool GetValue(const TCHAR* Match, float& OutValue) const;
	UE_API bool GetValue(const TCHAR* Match, FString& OutValue) const;

	// A step stops the loop by requesting exit: init starts no further step. The first request wins. Reason must outlive the context.
	UE_API void RequestExit(const TCHAR* Reason, int32 ExitCode = 0);
	UE_API bool IsExitRequested() const;
	UE_API const TCHAR* GetExitReason() const;
	UE_API int32 GetExitCode() const;

	// The loop that is running the calling step. This is how a step adds or requires steps, for example after it has
	// loaded modules. Only a step on the thread that drives the loop can change the loop.
	UE_API FLoop& GetLoop() const;

	// Objects are published under the id of the step that made them and found as the type they were published as.
	// Find takes no lock, so thread safe steps can publish while others look up. An id is published once: what Find
	// returns stays valid until the loop that ran while it was published exits or the context is destroyed, and
	// publishing the id again before that is fatal.
	template <typename ObjectType>
	void Set(FStepId Id, ObjectType* Object)
	{
		SetObject(Id, GetTypeId<ObjectType>(), Object, nullptr);
	}

	// Same as Set, but the context owns the object and destroys it in reverse order of creation.
	template <typename ObjectType, typename... ArgTypes>
	ObjectType& Add(FStepId Id, ArgTypes&&... Args)
	{
		ObjectType* Object = new ObjectType(Forward<ArgTypes>(Args)...);
		SetObject(Id, GetTypeId<ObjectType>(), Object, [](void* Ptr) { delete static_cast<ObjectType*>(Ptr); });
		return *Object;
	}

	template <typename ObjectType>
	ObjectType* Find(FStepId Id) const
	{
		return static_cast<ObjectType*>(FindObject(Id, GetTypeId<ObjectType>()));
	}

private:
	friend class FPlanner;

	static constexpr int32 MaxObjects = 64;

	struct FObject
	{
		FStepId Id;
		uint64 Type = 0;
		void* Ptr = nullptr;
		void (*Destroy)(void*) = nullptr;
	};

	// A hash of the type name, so it is the same in every module.
	template <typename ObjectType>
	static uint64 GetTypeId()
	{
		static const uint64 Id = UE::HashStringFNV1a<uint64>(FStringView(GetGeneratedTypeName<ObjectType>()));
		return Id;
	}

	UE_API void SetObject(FStepId Id, uint64 Type, void* Ptr, void (*Destroy)(void*));
	UE_API void* FindObject(FStepId Id, uint64 Type) const;
	// Releases the objects from Mark on: the owned ones are destroyed in reverse order of creation.
	void Release(int32 Mark);
	void ResetExitRequest();

	// Writers lock and publish a slot by raising NumObjects. Slots are not changed or removed while steps run.
	UE::FMutex Mutex;
	FObject Objects[MaxObjects];
	std::atomic<int32> NumObjects = 0;
	std::atomic<const TCHAR*> ExitReason = nullptr;
	std::atomic<int32> ExitCode = 0;
	FLoop* Loop = nullptr;
};

} // namespace UE::MainLoop

#undef UE_API
