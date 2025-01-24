// Copyright Epic Games, Inc. All Rights Reserved.

#include "Templates/RefCounting.h"

void FRefCountBase::CheckRefCountIsNonZero() const
{
	check(!"Release() was called on an object which is already at a zero refcount.");
}