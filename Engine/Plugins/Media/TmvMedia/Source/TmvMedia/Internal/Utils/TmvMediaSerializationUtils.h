// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#define UE_API TMVMEDIA_API

class FJsonObject;
class FText;
class UStruct;

namespace UE::TmvMedia::SerializationUtils
{
	/**
	 * Utility function to deserialize a struct object from json which supports InstancedStruct fields. 
	 */
	UE_API bool DeserializeFromJson(
		const TSharedRef<FJsonObject>& InJsonObject,
		const UStruct* InStruct,
		void* InNativeObject,
		FText& OutErrorMessage);

	/**
	 * Utility function to serialize a struct object to json which supports InstancedStruct fields. 
	 */
	UE_API TSharedPtr<FJsonObject> SerializeToJson(const UStruct* InStruct, const void* InObject);
}

#undef UE_API