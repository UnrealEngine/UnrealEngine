// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "IElectraDecoderResourceDelegateBase.h"

class IElectraDecoderResourceDelegateAndroid : public IElectraDecoderResourceDelegateBase
{
public:
	virtual ~IElectraDecoderResourceDelegateAndroid() = default;
};

using IElectraDecoderResourceDelegate = IElectraDecoderResourceDelegateAndroid;
