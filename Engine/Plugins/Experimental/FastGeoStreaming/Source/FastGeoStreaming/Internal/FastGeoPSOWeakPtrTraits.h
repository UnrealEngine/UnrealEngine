// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PSOPrecacheComponent.h"
#include "FastGeoWeakElement.h"

// Specialization: if T : FFastGeoComponent -> use FWeakFastGeoComponent
template<typename T>
struct TPSOWeakPtrTraits<T, typename TEnableIf<TIsDerivedFrom<T, FFastGeoComponent>::Value>::Type>
{
	using WeakType = FWeakFastGeoComponent;

	static WeakType Make(T* Ptr) { return WeakType(Ptr); }
	static T* Get(const WeakType& W) { return W.Get<T>(); }
};