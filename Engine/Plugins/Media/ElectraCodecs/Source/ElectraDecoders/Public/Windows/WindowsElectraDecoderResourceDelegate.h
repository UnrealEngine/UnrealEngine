// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IElectraDecoderResourceDelegateBase.h"

class IElectraDecoderResourceDelegateWindows : public IElectraDecoderResourceDelegateBase
{
public:
	virtual ~IElectraDecoderResourceDelegateWindows() = default;
};


using IElectraDecoderResourceDelegate = IElectraDecoderResourceDelegateWindows;
