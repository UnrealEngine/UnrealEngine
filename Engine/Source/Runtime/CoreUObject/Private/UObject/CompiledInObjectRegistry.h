// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#if UE_WITH_CONSTINIT_UOBJECT 

#include "Misc/TVariant.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/RegisterCompiledInObjects.h"

class FCompiledInObjectRegistry
{
    UE_NONCOPYABLE(FCompiledInObjectRegistry);
    FCompiledInObjectRegistry() = default;
    ~FCompiledInObjectRegistry() = default;

    // Linked list of objects to construct. New items are added here, before items that may have
    // already been partially processed which are indicated by the following pointers.
    FRegisterCompiledInObjects* ListHead = nullptr;
    // First block of objects that have already been processed by AddAndHashObjects
    FRegisterCompiledInObjects* AlreadyAdded = nullptr;
    // First block of objects that have already been processed by FinishConstructingObjects
    FRegisterCompiledInObjects* AlreadyConstructed = nullptr;

public:
    static FCompiledInObjectRegistry& Get()
    {
        static FCompiledInObjectRegistry Singleton;
        return Singleton;
    }

    /** Add the given set of objects to the linked list of items to process. */
    void AddObjects(FRegisterCompiledInObjects* Info);

    /** Remove all objects after all construction work is complete. */
    void EmptyObjects();

    /** Return whether there are any registrants that have not yet been added and constructed. */
    [[nodiscard]] bool HasPendingObjects() const;

    /** Initialize the name and index of all pending objects and add them to the object hash. */
    void AddAndHashObjects();

    /** Finalize construction of all pending objects */
    void FinishConstructingObjects(FName InModuleName);

    /** Assemble reference token stream for all registered classes. */
    void AssembleReferenceTokenStream();

private:
    template<typename FUNCTOR>
    void IterateObjects(FRegisterCompiledInObjects* Stop, FUNCTOR&& F);

    template<typename FUNCTOR>
    void IterateScriptStructs(FRegisterCompiledInObjects* Stop, FUNCTOR&& F);

    template<typename FUNCTOR>
    void IterateClasses(FRegisterCompiledInObjects* Stop, FUNCTOR&& F);

    template<typename FUNCTOR>
    void IterateIntrinsicClasses(FRegisterCompiledInObjects* Stop, FUNCTOR&& F);

};


inline void FCompiledInObjectRegistry::AddObjects(FRegisterCompiledInObjects* Info)
{
    // Insert new objects at the head of the list - AlreadyAdded/AlreadyConstructed keeps track of what we've already processed
    Info->ListNext = ListHead;
    ListHead = Info;
}

#endif // UE_WITH_CONSTINIT_UOBJECT 