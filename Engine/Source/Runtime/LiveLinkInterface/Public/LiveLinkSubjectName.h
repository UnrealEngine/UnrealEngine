// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/UEOps.h"
#include "Serialization/Archive.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealNames.h"
#include "UObject/ObjectMacros.h"
#include "LiveLinkSubjectName.generated.h"

class FArchive;

USTRUCT(BlueprintType)
struct FLiveLinkSubjectName
{
public:
	GENERATED_BODY()

	FLiveLinkSubjectName() = default;
	FLiveLinkSubjectName(FName InName) : Name(InName) {}
	FLiveLinkSubjectName(EName InName) : Name(InName) {}

	// Name of the subject
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Live Link")
	FName Name;

	bool IsNone() const { return Name.IsNone(); }
	FString ToString() const { return Name.ToString(); }

	// FName operators
	operator FName&() { return Name; }
	operator const FName&() const { return Name; }

	bool operator==(const FLiveLinkSubjectName& Other) const { return Name == Other.Name; }
	bool operator==(const FName Other) const { return Name == Other; }

	friend FArchive& operator<<(FArchive& Ar, FLiveLinkSubjectName& InSubjectName)
	{
		Ar << InSubjectName.Name;
		return Ar;
	}
	
	friend inline uint32 GetTypeHash(const FLiveLinkSubjectName& Value)
	{
		return GetTypeHash(Value.Name);
	}
};
